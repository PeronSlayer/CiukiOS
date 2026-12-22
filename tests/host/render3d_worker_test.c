/* Actual production worker queue, staging ownership, deadlines and cleanup.
 * Hardware nomination and user address space are host boundaries. GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/desktop.h>
#include <ciuki/display.h>
#include <ciuki/w32_core.h>
#define CIUKI_CPU_H
static uint32_t irq_depth;
static void (*after_irq_restore)(void);
static unsigned restores_before_hook;   /* fx-hlpanic: outermost restores the hook lets pass */
static uint32_t irq_save(void) { return irq_depth++; }
static void irq_restore(uint32_t f) {
    irq_depth=f;
    if (!f && after_irq_restore) {
        if (restores_before_hook) { restores_before_hook--; return; }
        void (*hook)(void)=after_irq_restore; after_irq_restore=0; hook();
    }
}
#ifdef CIUKI_RENDER3D_CORE_SOURCE
#include CIUKI_RENDER3D_CORE_SOURCE
#else
#include "../../src/kernel/core/render3d_transport.c"
#endif
/* fx-kmod K2: w32_render3d_unbind (core/render3d_transport.c) logs a retained
 * service through klog, a strong reference even where the linker drops the
 * call; render3d.c's own klog is weak. A harness that captures the line
 * (kmod_unbind_render3d_test.c) defines RENDER3D_WORKER_OWN_KLOG and its own. */
#ifndef RENDER3D_WORKER_OWN_KLOG
void klog(const char *fmt, ...) { (void)fmt; }
#endif
volatile uint64_t g_ticks;
static unsigned allocations, allocation_calls, dispatches, sleep_count;
static uint32_t physical_bytes, physical_peak;
static struct { void *p; uint32_t bytes; } blocks[9000];
static bool stop_worker, fail_alloc, fail_read, fail_write;
static struct process process={.pid=7,.state=PROC_LIVE};
static struct proc_thread thread={.process=&process};
static struct fb_device device={.present=true,.generation=42};
static unsigned char user_memory[R3D_MAX_SIZE*R3D_MAX_SIZE*4u];
static unsigned presents, prepares;
static int preparation=-ENODEV;
int render3d_native_prepare(void) { prepares++; return preparation; }
/* fx-glqual: the bound owner's read-only "admission in progress" answer.
 * fx-hlpanic: it may sleep (both owners take the fbdev presenter kmutex in
 * fbdev_render3d_mode_refused); never asked inside an irq_save section
 * (render3d_atomic_test.c runs the real kmutex and sync.c checks). */
static bool admission_in_progress;
static unsigned pending_checks;
bool render3d_native_pending(void) { assert(!irq_depth); pending_checks++; return admission_in_progress; }
static void (*before_resume)(void);
void *desktop_buffer_alloc(uint32_t n,enum mm_owner owner) {
    (void)owner;
    if (fail_alloc) return 0;
    uint32_t bytes=(n+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    void *p=malloc(bytes);
    if (p) {
        unsigned i=0; while (i<9000 && blocks[i].p) i++; assert(i<9000);
        blocks[i].p=p; blocks[i].bytes=bytes;
        allocations++; allocation_calls++; physical_bytes+=bytes;
        if (physical_bytes>physical_peak) physical_peak=physical_bytes;
    }
    return p;
}
void desktop_buffer_free(void *p,uint32_t n,enum mm_owner owner) {
    (void)owner;
    if (p) {
        unsigned i=0; while (i<9000 && blocks[i].p!=p) i++; assert(i<9000);
        assert(blocks[i].bytes==((n+PAGE_SIZE-1)&~(PAGE_SIZE-1)));
        physical_bytes-=blocks[i].bytes; blocks[i].p=0;
        assert(allocations);allocations--;free(p);
    }
}
struct process *proc_find(uint32_t p) { return p==7 ? &process : 0; }
const struct fb_device *fbdev_get(void) { return &device; }
int display_worker_start(void) { return 0; }
void display_worker_wake(void) { }
/* fx-q3mesa: callers blocked on job completion lend priority to the worker. */
static struct task worker_task;
static unsigned owner_sets;
struct task *display_worker_task(void) { return &worker_task; }
/* owner_sets counts the job queue's owner (set once); fx-q3cpu round 3:
 * the service reservation (render3d_transport.c) sets its own per holder. */
void kwait_set_owner(struct kwait *q,struct task *owner) { q->owner=owner; if (q==&job_completions) owner_sets++; }
/* fx-q3cpu round 3: the calling thread, which reserves the service around
 * a CONTROL_REF; service_handover models another holder (the worker's poll)
 * that gives it back when the caller waits. */
static struct task caller_task;
struct task *g_current=&caller_task;
static unsigned service_handover;
static void (*after_user_read)(void),(*before_service_handover)(void),(*before_worker_poll)(void);
unsigned service_waits; /* read by render3d_completion_test.c */
/* The caller's memory: user_memory at address 1 (fx-q3cpu round 5: any
 * address inside it, for records that name several ranges). */
int ua_read(const struct uaddr *u,void *out,uint32_t address,uint32_t n) {
    (void)u;
    if (fail_read || !address || address-1u>sizeof(user_memory) || n>sizeof(user_memory)-(address-1u)) return -EFAULT;
    memcpy(out,user_memory+address-1u,n);
    if (after_user_read) { void (*hook)(void)=after_user_read; after_user_read=0; hook(); }
    return 0;
}
int ua_write(const struct uaddr *u,uint32_t address,const void *data,uint32_t n) {
    (void)u;
    if (fail_write || !address || address-1u>sizeof(user_memory) || n>sizeof(user_memory)-(address-1u)) return -EFAULT;
    memcpy(user_memory+address-1u,data,n);return 0;
}
void task_sleep_ms(uint32_t ms) { g_ticks+=ms;sleep_count++;if (!stop_worker) { dispatches++;w32_render3d_poll(); } }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks+ms; }
bool kwait_wait_until(struct kwait *q,kwait_cond_fn cond,void *arg,uint64_t deadline)
{
    if (q==&service_waiters) {
        assert(service_handover && service_holder && service_holder!=g_current && q->owner==service_holder);
        if (before_service_handover) { void (*hook)(void)=before_service_handover; before_service_handover=0; hook(); }
        service_handover--; service_waits++; service_holder=0; return true;
    }
    if (!cond(arg) && !stop_worker) {
        if (before_worker_poll) { void (*hook)(void)=before_worker_poll; before_worker_poll=0; hook(); }
        dispatches++;w32_render3d_poll();
    }
    if (q==&job_completions && before_resume && cond(arg)) {
        void (*hook)(void)=before_resume; before_resume=0; hook();
    }
    if (!cond(arg)) g_ticks=deadline;
    return cond(arg);
}
void kwait_wake_all(struct kwait *q) { (void)q; }
int render3d_native_init(struct render3d_service *s,const struct render3d_host *h) {
    render3d_init(s,h,device.generation,0,0,(struct render3d_extent){0});return 0;
}
static unsigned direct_presents, gpu_presents;
static bool direct_ok;
int display_present_render3d(void *x,uint32_t p,const struct ciuki_w32_render3d_args *a,const void *v,uint32_t b) {
    (void)x;
    assert(p==7 && a->token==1234 && a->pitch==a->width*4 && b==a->width*a->height*4);
    /* f7-15 contract: NULL pixels first ask for the direct path only; this
     * presenter has none, so the dispatcher reads back and calls again.
     * fx-glperf: with direct_ok it is the GPU scanout and needs no pixels. */
    if (!v && direct_ok) { gpu_presents++; return 0; }
    if (!v) { direct_presents++; return -EOPNOTSUPP; }
    for (unsigned i=0;i<b;i++) assert(((const unsigned char *)v)[i]==(unsigned char)(i*37));
    presents++;return 0;
}
/* fx-glwindow: the windowed swap reaches the drawable presenter after the
 * fence and the owned-linear proof, with no payload; its outputs return. */
static unsigned window_presents;
int display_drawable_present(void *x,uint32_t p,struct ciuki_w32_render3d_args *a) {
    assert(x==service && p==7 && a->token==77 && !a->bytes && a->pitch==a->width*4);
    window_presents++; a->kind=31; a->levels=2; a->width=a->height=16; return 0;
}
static struct ciuki_w32_render3d_args query(void) {
    return (struct ciuki_w32_render3d_args){.action=CIUKI_R3D_QUERY,.address=1,.bytes=sizeof(struct ciuki_r3d_caps),
        .kind=CIUKI_R3D_D16,.format=CIUKI_R3D_ARGB8888,.width=64,.height=64};
}
static bool qualified=true;
static bool is_qualified(void *ctx,uint32_t generation)
{ (void)ctx; return qualified && generation==device.generation; }
static int unused_layout(void *ctx,struct render3d_resource *r)
{ (void)ctx;(void)r;assert(false);return -EIO; }
static int unused_execute(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ (void)ctx;(void)q;(void)r;assert(false);return -EIO; }
static int unused_enter(void *ctx) { (void)ctx;assert(false);return -EIO; }
static void unused_leave(void *ctx) { (void)ctx;assert(false); }
static const struct ciuki_r3d_caps qualified_caps={.version=CIUKI_R3D_VERSION,.max_size=64,.features=R3D_FEATURES,
        .depth_formats=CIUKI_R3D_D16,.color_formats=CIUKI_R3D_ARGB8888};
static const struct render3d_backend qualified_backend={.features=R3D_FEATURES,.qualified=is_qualified,
        .layout=unused_layout,.validate=unused_execute,.enter=unused_enter,.leave=unused_leave,
        .execute=unused_execute,.idle=unused_enter,.quarantine=unused_leave,.max_size=64,.capabilities=&qualified_caps};
static int refresh_refusal;
static void complete_and_refresh(void) {
    admission_in_progress=false; preparation=0; w32_render3d_poll();
}
int render3d_native_refresh(struct render3d_service *s) {
    if (refresh_refusal) return refresh_refusal;
    if (!preparation && !s->backend) {
        s->backend=&qualified_backend; s->heap_first=4096; s->heap_end=8192;
    }
    return 0;
}
static void snapshots(void) {
    service->backend=&qualified_backend; service->heap_first=4096; service->heap_end=8192;
    unsigned before=dispatches, sleeps=sleep_count;
    for (unsigned i=0;i<100;i++) {
        struct ciuki_w32_render3d_args a=query();
        a.width=i%3 ? 32 : 640;
        qualified=i%2;
        w32_render3d_call(&thread,&a);
        struct ciuki_r3d_caps c;memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && c.generation==device.generation && !!c.features==(qualified && i%3));
    }
    qualified=true;
    for (unsigned i=0;i<4;i++) {
        struct ciuki_w32_render3d_args a=query(); a.width=32;
        if (i==1) a.format=CIUKI_R3D_RGB565;
        if (i==2) a.kind=0;
        if (i==3) a.levels=8;
        w32_render3d_call(&thread,&a);
        struct ciuki_r3d_caps c; memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && !!c.features==!i);
    }
    assert(dispatches==before && sleep_count==sleeps);
    service->backend=0; service->heap_first=service->heap_end=0;
}
static int full_layout(void *ctx,struct render3d_resource *r) {
    (void)ctx; r->reserved=(r->bytes+4095)&~4095u; return 0;
}
static int full_enter(void *ctx) { (void)ctx; return 0; }
static void full_leave(void *ctx) { (void)ctx; }
static int full_validate(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS]) {
    (void)ctx;(void)q;(void)r;return 0;
}
static int full_execute(void *ctx,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS]) {
    (void)ctx;assert(q->flags==R3D_COPY && !q->count);
    memcpy(r[3]->shadow,r[0]->shadow,r[0]->bytes);return 0;
}
static void exchange(struct ciuki_w32_render3d_args *a) {
    a->result=a->error=0;
    w32_render3d_call(&thread,a);
    assert(!a->error && a->result && !pending && !staging);
}
static void full_transfers(void) {
    static const struct ciuki_r3d_caps caps={.version=CIUKI_R3D_VERSION,.max_size=1024,
        .max_width=1024,.max_height=1024,.depth_formats=CIUKI_R3D_D16,.color_formats=CIUKI_R3D_ARGB8888,.features=R3D_FEATURES,.max_pixel_work=4*1024*1024};
    static const struct render3d_backend backend={.features=R3D_FEATURES,.qualified=is_qualified,
        .layout=full_layout,.validate=full_validate,.enter=full_enter,.leave=full_leave,
        .execute=full_execute,.idle=full_enter,.quarantine=unused_leave,.max_size=1024,.capabilities=&caps};
    static const unsigned sizes[][2]={{640,480},{800,600},{1024,768},{1024,1024}};
    service->backend=&backend; service->heap_first=4096; service->heap_end=24*1024*1024;
    for (unsigned size=0;size<4;size++) {
        unsigned w=sizes[size][0],h=sizes[size][1],bytes=w*h*4;
        struct ciuki_w32_render3d_args a=query();a.width=w;a.height=h;exchange(&a);
        struct ciuki_r3d_caps c;memcpy(&c,user_memory,sizeof(c));assert(c.features);
        a=(struct ciuki_w32_render3d_args){.generation=device.generation,.action=CIUKI_R3D_OPEN};exchange(&a);
        uint32_t context=a.context,resource[3];
        const unsigned kinds[]={R3D_COLOR,R3D_D16,R3D_LINEAR_COLOR};
        for (unsigned i=0;i<3;i++) {
            a=(struct ciuki_w32_render3d_args){.generation=device.generation,.context=context,
                .action=CIUKI_R3D_RESOURCE,.kind=kinds[i],.width=w,.height=h};exchange(&a);resource[i]=a.resource;
            unsigned n=i==1 ? bytes/2 : bytes;
            for (unsigned j=0;j<n;j++) user_memory[j]=(unsigned char)(j*37);
            a.action=CIUKI_R3D_UPLOAD;a.address=1;a.bytes=n;exchange(&a);
            memset(user_memory,0,n);a.action=CIUKI_R3D_READ;exchange(&a);
            for (unsigned j=0;j<n;j++) assert(user_memory[j]==(unsigned char)(j*37));
            /* Enlarged ingress must still reject a short owned attachment. */
            a.bytes=n-1;a.result=0;w32_render3d_call(&thread,&a);assert(a.error==EINVAL);
        }
        struct render3d_request q={.flags=R3D_COPY,.target=resource[0],.copy_target=resource[2]};
        memcpy(user_memory,&q,sizeof(q));
        a=(struct ciuki_w32_render3d_args){.generation=device.generation,.context=context,
            .action=CIUKI_R3D_SUBMIT,.address=1,.bytes=sizeof(q)};exchange(&a);
        a.action=CIUKI_R3D_PRESENT;a.resource=resource[2];a.width=w;a.height=h;
        a.pitch=w*4;a.token=1234;a.bytes=bytes;a.address=0;exchange(&a);
        {   /* fx-glwindow PRESENT_WINDOW */
            unsigned n=window_presents;
            struct ciuki_w32_render3d_args win={.generation=device.generation,.context=context,
                .action=CIUKI_R3D_PRESENT_WINDOW,.resource=resource[2],.width=w,.height=h,.pitch=w*4,.token=77,
                .sequence_lo=a.sequence_lo,.sequence_hi=a.sequence_hi,.ordinal_lo=a.ordinal_lo,.ordinal_hi=a.ordinal_hi};
            exchange(&win);
            assert(window_presents==n+1 && win.kind==31 && win.levels==2 && win.width==16 && win.height==16);
            win=(struct ciuki_w32_render3d_args){.generation=device.generation,.context=context,
                .action=CIUKI_R3D_PRESENT_WINDOW,.resource=resource[2],.width=w,.height=h,.pitch=w*4,.token=77,
                .sequence_lo=a.sequence_lo,.sequence_hi=a.sequence_hi,.ordinal_lo=a.ordinal_lo,.ordinal_hi=a.ordinal_hi,
                .address=1,.bytes=4};
            w32_render3d_call(&thread,&win); assert(win.error==EINVAL);           /* no payload */
            win.address=0; win.bytes=0; win.token=0; win.error=0;
            w32_render3d_call(&thread,&win); assert(win.error==EOPNOTSUPP);       /* no drawable */
            win.token=77; win.resource=resource[0]; win.error=0;
            w32_render3d_call(&thread,&win); assert(win.error==EINVAL);           /* not the owned linear copy */
            assert(window_presents==n+1 && !pending && !staging);
        }
        if (w==1024 && h==768) {
            /* fx-glperf (T23 b768d41c: gfxdemo 14.8 fps at 1024x768, 236 of
             * 261 kernel samples/s on the memset page): a GPU-presented frame
             * stages nothing, and the per-frame SUBMIT/PRESENT pair reuses
             * the client's one retained arena instead of allocating, zeroing
             * and freeing a job page and its payload on every call. */
            direct_ok=true;
            uint32_t base=physical_bytes; physical_peak=physical_bytes;
            unsigned calls=allocation_calls;
            for (unsigned frame=0;frame<16;frame++) {
                memcpy(user_memory,&q,sizeof(q));
                a=(struct ciuki_w32_render3d_args){.generation=device.generation,.context=context,
                    .action=CIUKI_R3D_SUBMIT,.address=1,.bytes=sizeof(q)};exchange(&a);
                a.action=CIUKI_R3D_PRESENT;a.resource=resource[2];a.width=w;a.height=h;
                a.pitch=w*4;a.token=1234;a.bytes=bytes;a.address=0;exchange(&a);
            }
            assert(gpu_presents==16 && physical_peak-base<bytes/8);
            assert(allocation_calls-calls<=2 && idle_job && idle_job->process==7);
            direct_ok=false;
            /* The CPU path still stages and presents the read-back frame. */
            a.result=a.error=0;exchange(&a);
            assert(presents==4 && direct_presents==4);
            presents--; direct_presents--;
        }
        a=(struct ciuki_w32_render3d_args){.generation=device.generation,.context=context,
            .action=CIUKI_R3D_CLOSE};exchange(&a);
        /* A closed client keeps no retained arena. */
        assert(!idle_job);
    }
    assert(presents==4 && direct_presents==4 && allocations==1);
    unsigned before=dispatches;
    for (unsigned action=CIUKI_R3D_UPLOAD;action<=CIUKI_R3D_PRESENT;action++) {
        if (action!=CIUKI_R3D_UPLOAD && action!=CIUKI_R3D_READ && action!=CIUKI_R3D_PRESENT) continue;
        struct ciuki_w32_render3d_args a={.action=action,.address=1,.bytes=CIUKI_R3D_WIRE_LIMIT+1};
        w32_render3d_call(&thread,&a);assert(a.error==EINVAL);
        a.error=0;a.bytes=R3D_MAX_SIZE*R3D_MAX_SIZE*4u+1;
        w32_render3d_call(&thread,&a);assert(a.error==EINVAL);
    }
    assert(dispatches==before);
    service->backend=0;service->heap_first=service->heap_end=0;
    puts("PASS production syscall/worker: qualified full-size color/D16 UPLOAD/READ, completed-copy PRESENT, exact resource sizes and wire ceiling");
}
static void budget(void) {
    uint32_t base=physical_bytes, count=0;
    static uint32_t pixels[32*32];
    bool full=false;
    for (unsigned i=0;i<R3D_CONTEXTS && !full;i++) {
        uint32_t ctx;
        assert(!render3d_create_context(service,100+i,R3D_SOFTWARE,&ctx));
        for (unsigned j=0;j<R3D_RESOURCES;j++) {
            uint32_t res;
            int e=render3d_create_resource(service,100+i,ctx,R3D_TEXTURE,32,32,pixels,sizeof(pixels),&res);
            assert(physical_bytes<=R3D_RAM_LIMIT);
            if (e) { assert(e==-ENOMEM); full=true; break; }
            count++;
        }
    }
    assert(full && count>3000 && count<4096);
    printf("PASS resident budget: %u small textures, peak=%u, limit=%u\n",count,physical_peak,R3D_RAM_LIMIT);
    /* Jobs and wire payloads share the very same resident limit. An otherwise
     * legal 4 MiB texture upload must fail before touching user memory. */
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_TEXTURE,.address=1,.bytes=1024*1024*4,
        .width=1024,.height=1024,.levels=1};
    uint32_t before=physical_bytes;
    w32_render3d_call(&thread,&a);
    assert(a.error==ENOMEM && physical_bytes==before && physical_peak<=R3D_RAM_LIMIT);
    /* A failed close retains pinned shadows and their charge. */
    service->quarantined=true;
    service->contexts[0].hardware=true;
    struct render3d_resource *pinned=&service->contexts[0].resources[0];
    pinned->hardware=true;
    pinned->references=1;
    assert(render3d_close(service)==-EIO && pinned->shadow && physical_bytes>base);
    before=physical_bytes;
    a=query(); device.generation++; w32_render3d_call(&thread,&a);
    assert(a.error==EIO && physical_bytes==before);
    /* Test-only proof of idle; production retains quarantine indefinitely. */
    pinned->references=0; service->quarantined=false;
    assert(!render3d_close(service) && physical_bytes==base);
}
static int reservation_try_step(void *arg)
{ assert(service_holder==g_current); (*(unsigned *)arg)++;return 23; }
static void reservation_try_tests(void)
{
    struct task other_holder={0};
    unsigned calls=0, waited=service_waits;
    service_holder=&other_holder;service_waiters.owner=&other_holder;
    assert(w32_render3d_try_locked(reservation_try_step,&calls)==-EBUSY && !calls && service_waits==waited);
    service_holder=0;service_waiters.owner=0;
    assert(w32_render3d_try_locked(reservation_try_step,&calls)==23 && calls==1 && !service_holder);
    service_enter();
    assert(w32_render3d_try_locked(reservation_try_step,&calls)==23 && calls==2 && service_holder==g_current);
    service_leave();
}
/* fx-q3submit: the submit worker (render3d_transport.c w32_render3d_drain)
 * with a family that keeps deferred command words (drm.h drm_driver drain). */
static unsigned drain_calls; static int drain_reply;
static bool drain_qualified(void *x,uint32_t g) { (void)x; (void)g; return true; }
static int drain_reserve(void *x) { (void)x; return 0; }
static void drain_unreserve(void *x) { (void)x; }
static int drain_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p)
{
    *p=s; *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=9,.generation=s->generation,.width=a->width,.height=a->height};
    return 0;
}
static int drain_close(void *p) { (void)p; return 0; }
static int drain_hook(void *p) { assert(p==service && service_holder==g_current); drain_calls++; return drain_reply; }
static void drain_tests(void)
{
    static struct drm_driver driver={.id=9,.open=drain_open,.close=drain_close};
    static struct render3d_backend backend;
    backend=(struct render3d_backend){.drm=&driver,.qualified=drain_qualified,.reserve=drain_reserve,.unreserve=drain_unreserve};
    const struct render3d_backend *saved_backend=service->backend; void *saved_device=service->device;
    bool saved_admission=service->admission;
    service->backend=&backend; service->device=service; service->admission=true;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=77,.generation=service->generation,
        .width=8,.height=8,.bytes=sizeof(info)};
    struct fb_device fb=device; fb.width=8; fb.height=8;
    assert(!drm_dispatch(service,7,&a,&info,sizeof(info),&fb,true) && service->drm);
    /* Nothing was deferred: the worker asks nobody. */
    assert(!drain_wanted && !w32_render3d_drain() && !drain_calls);
    /* A family without the hook: one look, then quiet. */
    drain_wanted=true; assert(!w32_render3d_drain() && !drain_wanted && !drain_calls);
    /* Words still wait: asked every tick, under the reservation, released after. */
    driver.drain=drain_hook; drain_reply=1; drain_wanted=true;
    assert(w32_render3d_drain() && w32_render3d_drain() && drain_calls==2 && drain_wanted && !service_holder);
    /* A request holds the reservation (it hands its own words over): the
     * driver is not entered, the worker asks again next tick, nobody waits. */
    struct task other_holder={0}; unsigned waited=service_waits;
    service_holder=&other_holder; service_waiters.owner=&other_holder;
    assert(w32_render3d_drain() && drain_calls==2 && drain_wanted && service_waits==waited);
    service_holder=0; service_waiters.owner=0;
    /* A frame of another generation is the poll's business. */
    device.generation++; assert(!w32_render3d_drain() && drain_calls==2 && !drain_wanted); device.generation--;
    /* Nothing waits any more: quiet until the next control. */
    drain_wanted=true; drain_reply=0;
    assert(!w32_render3d_drain() && drain_calls==3 && !drain_wanted && !w32_render3d_drain() && drain_calls==3);
    /* A fault the driver saw quarantines the service, as a failed poll. */
    drain_wanted=true; drain_reply=-EIO;
    assert(!w32_render3d_drain() && drain_calls==4 && !drain_wanted && service->quarantined && service->faulted && !service->admission);
    service->quarantined=service->faulted=false; driver.drain=NULL;
    assert(!drm_close_service(service) && !service->drm);
    service->backend=saved_backend; service->device=saved_device; service->admission=saved_admission;
    puts("PASS fx-q3submit submit worker: asks the family's drain once a tick only while words wait, never while a request holds the service, never waits; families without the hook untouched");
}
/* A recovered device needs a fresh service even when every QUERY uses the
 * cached zero-cap path and no new OPEN has reached the worker yet. */
static void retired_background_service(void)
{
    assert(service && !service->ram_bytes && !service->queued && !service->drm);
    uint32_t generation=device.generation;
    service->next_handle=50;service->sequence=75;
    service->quarantined=service->faulted=true;service->admission=false;
    service->backend=NULL;service->device=NULL;service->hardware_retired=true;
    fail_alloc=true;w32_render3d_poll();assert(!service && !caps_snapshot.version);
    fail_alloc=false;preparation=0;refresh_refusal=0;qualified=true;
    w32_render3d_poll();
    assert(service && !service->quarantined && service->generation==generation &&
        service->next_handle==50 && service->sequence==75);
    unsigned before=dispatches;
    struct ciuki_w32_render3d_args a=query();w32_render3d_call(&thread,&a);
    struct ciuki_r3d_caps c;memcpy(&c,user_memory,sizeof(c));
    assert(!a.error && c.features==R3D_FEATURES && c.generation==generation && dispatches==before);
    puts("PASS recovered service: idle worker publishes fresh cached caps without an OPEN; allocation retry preserves generation, handles and fences");
    preparation=-ENODEV;service->backend=NULL;service->heap_first=service->heap_end=0;
}
static void drm_accounting_tests(void)
{
    memset(drm_step_pids,0,sizeof(drm_step_pids));
    for(unsigned kind=CIUKI_DRM_QUERY;kind<=CIUKI_DRM_BUFFERS;kind++) drm_steps_call(7,kind);
    drm_steps_call(7,UINT32_MAX);
    struct drm_steps *stats=drm_steps_find(7,false);assert(stats);
    for(unsigned kind=CIUKI_DRM_QUERY;kind<=CIUKI_DRM_BUFFERS;kind++) assert(stats->calls[kind]==1);
    struct wire_job j={.process=7,.t_taken=100,.args={.action=CIUKI_R3D_DRM}};
    for(unsigned kind=CIUKI_DRM_QUERY;kind<=CIUKI_DRM_BUFFERS;kind++) {
        j.args.kind=kind; drm_steps_worker(&j,110);
    }
    assert(stats->upload_cycles==10 && stats->present_cycles==40 && !irq_depth);
    j.process=8;drm_steps_worker(&j,120);
    assert(stats->upload_cycles==10 && stats->present_cycles==40);
    drm_steps_call(8,CIUKI_DRM_READ);
    assert(drm_steps_find(8,false)->calls[CIUKI_DRM_READ]==1);
    assert(stats->upload_cycles==10 && stats->present_cycles==40);
    memset(drm_step_pids,0,sizeof(drm_step_pids));
    puts("PASS per-kind DRM syscall counts and worker upload/present time, caller controls excluded, PID windows isolated");
}
int main(int argc,char **argv) {
    drm_accounting_tests();
    reservation_try_tests();
    struct ciuki_w32_render3d_args a=query();
    assert(!w32_render3d_call(&thread,&a) && !a.error && a.result && dispatches==1);
    struct ciuki_r3d_caps c;memcpy(&c,user_memory,sizeof(c));
    assert(c.version==CIUKI_R3D_VERSION && c.generation==42 && !c.features && allocations==1 && !staging && !pending);
    if (argc==2 && !strcmp(argv[1],"budget")) { budget(); goto done; }
    full_transfers();
    unsigned calls=dispatches, sleeps=sleep_count;
    for (unsigned i=0;i<10000;i++) {
        a=query(); w32_render3d_call(&thread,&a); assert(!a.error && a.result);
    }
    assert(dispatches==calls && sleep_count==sleeps);
    /* wine9-direct3d-port.md, Private capability query: metadata QUERY never
     * starts qualification. render3d-hardware-integration.md, amendment 1:
     * repeated positive/negative snapshots need no scheduling or allocation.
     * OPEN still waits and must propagate timeout/busy without authority. */
    const int waits[]={-ETIMEDOUT,-EBUSY};
    for (unsigned hardware=0;hardware<2;hardware++) {
        service->backend=hardware ? &qualified_backend : 0;
        service->heap_first=hardware ? 4096 : 0;
        service->heap_end=hardware ? 8192 : 0;
        for (unsigned i=0;i<ARRAY_SIZE(waits);i++) {
            preparation=waits[i];
            unsigned checked=prepares,dispatched=dispatches,slept=sleep_count,allocated=allocations;
            a=query();w32_render3d_call(&thread,&a);
            memcpy(&c,user_memory,sizeof(c));
            assert(!a.error && a.result && !!c.features==hardware && c.generation==device.generation);
            assert(prepares==checked && dispatches==dispatched && sleep_count==slept && allocations==allocated);
            a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_OPEN,.generation=device.generation};
            w32_render3d_call(&thread,&a);
            assert(prepares==checked+1 && a.error==(unsigned)-waits[i] && !a.result && !pending && !staging);
            assert(dispatches==dispatched && sleep_count==slept && allocations==allocated);
        }
    }
    preparation=-ENODEV;
    snapshots();
    /* Background worker refresh attaches an empty software service after
     * qualification. A metadata query itself must not trigger that work. */
    a=query(); w32_render3d_call(&thread,&a);
    memcpy(&c,user_memory,sizeof(c)); assert(!a.error && !c.features);
    calls=dispatches; preparation=0;
    a=query(); w32_render3d_call(&thread,&a);
    memcpy(&c,user_memory,sizeof(c));
    assert(!a.error && !c.features && dispatches==calls);
    w32_render3d_poll();
    a=query(); w32_render3d_call(&thread,&a);
    memcpy(&c,user_memory,sizeof(c));
    assert(!a.error && c.features==R3D_FEATURES && dispatches==calls);
    calls=dispatches;
    a=query(); w32_render3d_call(&thread,&a); assert(!a.error && dispatches==calls);
    preparation=-ENODEV; service->backend=0; service->heap_first=service->heap_end=0;
    {
        /* fx-glqual, the upd12p order: Quake III's second wglCreateContext
         * queried before its lease's 2D activation; the worker's service had
         * no backend yet and the caps had no features, which opengl32 read as
         * "target_unqualified". While the bound owner says the admission of
         * the current mode is in progress, QUERY answers EBUSY (cached
         * snapshot and worker answer alike) and writes no caps; it still
         * starts nothing (no prepare, no allocation). */
        static const uint8_t sentinel=0xa5;
        admission_in_progress=true;
        unsigned prepared=prepares,dispatched=dispatches,allocated=allocations;
        memset(user_memory,sentinel,sizeof(struct ciuki_r3d_caps));
        a=query(); w32_render3d_call(&thread,&a);
        assert(a.error==EBUSY && !a.result && prepares==prepared && dispatches==dispatched && allocations==allocated);
        assert(user_memory[0]==sentinel && user_memory[sizeof(struct ciuki_r3d_caps)-1]==sentinel);
        device.generation++;   /* the lease's new mode: the snapshot is stale, the worker answers */
        a=query(); w32_render3d_call(&thread,&a);
        assert(a.error==EBUSY && !a.result && prepares==prepared && dispatches==dispatched+1 && user_memory[0]==sentinel);
        assert(service && service->generation==device.generation && !service->backend);
        dispatched=dispatches;
        a=query(); w32_render3d_call(&thread,&a);
        assert(a.error==EBUSY && dispatches==dispatched && prepares==prepared);
        /* Completion before refresh is still transient. The old software
         * service has not published the admitted backend/caps yet. */
        admission_in_progress=false; preparation=0;
        a=query(); w32_render3d_call(&thread,&a);
        assert(a.error==EBUSY && !a.result && dispatches==dispatched && prepares==prepared);
        assert(user_memory[0]==sentinel && !service->backend);
        /* A refused attachment has not published the completed admission. */
        const int refresh_errors[]={-EBUSY,-EAGAIN,-ETIMEDOUT};
        for (unsigned i=0;i<ARRAY_SIZE(refresh_errors);i++) {
            refresh_refusal=refresh_errors[i];
            w32_render3d_poll();
            a=query(); w32_render3d_call(&thread,&a);
            assert(a.error==EBUSY && !a.result && !service->backend && user_memory[0]==sentinel);
        }
        refresh_refusal=0;
        /* Refresh just after any outermost IRQ restore of the cached query
         * must not turn its older zero-feature snapshot into a terminal
         * answer. fx-hlpanic: the query restores before it asks the owner
         * (a refresh there is seen by its second snapshot: the new caps) and
         * after its verdict (fx-cxrevdisp's case: EBUSY on the older
         * snapshot). Each point is tried in turn until none is left. */
        bool seen_busy=false, seen_caps=false;
        for (unsigned k=0;;k++) {
            if (k) {   /* this mode's admission unpublished again */
                preparation=-ENODEV; service->backend=0; service->heap_first=service->heap_end=0;
                admission_in_progress=true;
                a=query(); w32_render3d_call(&thread,&a); assert(a.error==EBUSY);
                admission_in_progress=false; preparation=0;
            }
            memset(user_memory,sentinel,sizeof(struct ciuki_r3d_caps));
            after_irq_restore=complete_and_refresh; restores_before_hook=k;
            a=query(); w32_render3d_call(&thread,&a);
            bool fired=!after_irq_restore;
            after_irq_restore=0; restores_before_hook=0;
            memcpy(&c,user_memory,sizeof(c));
            assert(!irq_depth && dispatches==dispatched && prepares==prepared);
            bool busy_answer=a.error==EBUSY && !a.result && user_memory[0]==sentinel;
            bool caps_answer=!a.error && a.result && c.features==R3D_FEATURES && c.generation==device.generation;
            if (!fired) { assert(busy_answer && k); complete_and_refresh(); break; }
            assert(service->backend==&qualified_backend && (busy_answer || caps_answer));
            seen_busy|=busy_answer; seen_caps|=caps_answer;
        }
        assert(seen_busy && seen_caps && !irq_depth);
        /* A new query sees the attachment and caps published together. */
        a=query(); w32_render3d_call(&thread,&a);
        memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && a.result && c.features==R3D_FEATURES && c.generation==device.generation && dispatches==dispatched);
        /* A worker in flight publishes no authority: EBUSY, not "no features". */
        polling=true; dispatched=dispatches;
        a=query(); w32_render3d_call(&thread,&a);
        assert(a.error==EBUSY && !a.result && dispatches==dispatched);
        polling=false;
        /* Really unqualified (no admission in progress): the record without
         * features, the provider's verdict, at once. */
        preparation=-ENODEV; service->backend=0; service->heap_first=service->heap_end=0;
        unsigned checks=pending_checks;
        a=query(); w32_render3d_call(&thread,&a);
        memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && a.result && !c.features && pending_checks==checks+1 && dispatches==dispatched);
        assert(prepares==prepared && allocations>=allocated);
        /* A definitive admission refusal also settles at the next worker
         * refresh; no endless EBUSY after a negative decision. */
        admission_in_progress=true;
        a=query(); w32_render3d_call(&thread,&a); assert(a.error==EBUSY);
        admission_in_progress=false;
        a=query(); w32_render3d_call(&thread,&a); assert(a.error==EBUSY);
        refresh_refusal=-EIO;   /* a hard failure is a definitive negative */
        w32_render3d_poll();
        refresh_refusal=0;
        a=query(); w32_render3d_call(&thread,&a); memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && a.result && !c.features);
        /* An unfinished answer for the old mode grants no authority over
         * a new mode, including an immediately unqualified one. */
        admission_in_progress=true;
        a=query(); w32_render3d_call(&thread,&a); assert(a.error==EBUSY);
        admission_in_progress=false; device.generation++;
        a=query(); w32_render3d_call(&thread,&a); memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && a.result && !c.features && c.generation==device.generation);
        /* An uncached query's reply is produced while admission is pending.
         * A second poll publishes completion before the caller resumes:
         * its older reply must retain EBUSY, not turn into terminal zero. */
        admission_in_progress=true; device.generation++;
        memset(user_memory,sentinel,sizeof(c));
        before_resume=complete_and_refresh;
        a=query(); w32_render3d_call(&thread,&a);
        assert(a.error==EBUSY && !a.result && !before_resume && !irq_depth);
        assert(service->backend==&qualified_backend && user_memory[0]==sentinel);
        a=query(); w32_render3d_call(&thread,&a); memcpy(&c,user_memory,sizeof(c));
        assert(!a.error && a.result && c.features==R3D_FEATURES && c.generation==device.generation);
        preparation=-ENODEV; service->backend=0; service->heap_first=service->heap_end=0;
        puts("PASS fx-cxrevdisp QUERY: completed admission stays transient until worker publication; definitive refusal settles; old generation never poisons the next mode");
        puts("PASS fx-cxrevdisp publication: refresh after cached snapshot and before queued caller resume cannot turn an older transient reply into terminal zero");
        puts("PASS fx-hlpanic contract: the owner's admission answer (it may sleep) is never asked inside an irq_save section; a refresh at any restore of the cached query gives EBUSY or the new caps");
        puts("PASS fx-glqual QUERY: an admission in progress answers EBUSY (cached and worker, no caps, no prepare), a worker in flight EBUSY, the admitted mode its caps, a really unqualified one no features");
    }
    fail_write=true;a=query();w32_render3d_call(&thread,&a);assert(a.error==EFAULT && !pending && !staging);fail_write=false;
    stop_worker=true;device.generation++;a=query();unsigned before=sleep_count;
    w32_render3d_call(&thread,&a);assert(a.error==ETIMEDOUT && sleep_count-before<=2000);
    assert(!pending && !staging && allocations==1);stop_worker=false;
    fail_alloc=true;a=query();w32_render3d_call(&thread,&a);assert(a.error==ENOMEM);fail_alloc=false;
    device.generation++;a=query();w32_render3d_call(&thread,&a);
    memcpy(&c,user_memory,sizeof(c));assert(!a.error && c.generation==device.generation && allocations==1);
    uint32_t ctx,res;
    assert(!render3d_create_context(service,7,R3D_SOFTWARE,&ctx));
    assert(!render3d_create_resource(service,7,ctx,R3D_COLOR,8,8,0,0,&res));
    process.state=PROC_STOPPING;w32_render3d_poll();assert(!service->ram_bytes && allocations==1);
    process.state=PROC_LIVE;
done:
    {
        unsigned prepared=prepares,dispatched=dispatches,allocated=allocations;
        a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,
            .generation=device.generation,.token=1234,.address=1,.bytes=sizeof(struct ciuki_drm_info),.width=8,.height=8};
        /* Read-only DRM metadata may reach the worker without a lease, but
         * this fixture has no nominated DRM backend and cannot grant caps. */
        assert(!w32_render3d_call(&thread,&a) && a.error==EACCES && !a.result);
        assert(prepares==prepared && dispatches==dispatched+1 && allocations==allocated && !pending && !staging);
        dispatched=dispatches;
        a.kind=CIUKI_DRM_OPEN;a.error=0;
        assert(!w32_render3d_call(&thread,&a) && a.error==EACCES && !a.result);
        assert(prepares==prepared && dispatches==dispatched && allocations==allocated);
        puts("PASS unleased DRM: metadata query without qualification grants no caps; OPEN refused before preparation/allocation/worker wake");
        /* fx-anim3d: the desktop's token is no lease: without the display
         * module's desktop authority (display_drawable.c) it opens nothing. */
        dispatched=dispatches;
        a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.generation=device.generation,
            .token=CIUKI_DRM_DESKTOP_TOKEN,.address=1,.bytes=sizeof(struct ciuki_drm_info),.width=8,.height=8};
        assert(!w32_render3d_call(&thread,&a) && a.error==EACCES && !a.result && dispatches==dispatched);
        a.kind=CIUKI_DRM_PRESENT_BOXES; a.bytes=sizeof(struct ciuki_present_drawable); a.error=0;
        assert(!w32_render3d_call(&thread,&a) && a.error==EACCES && !a.result && dispatches==dispatched);
        a.bytes=4; a.error=0;   /* a PRESENT_BOXES record of the wrong size fails the wire check first */
        assert(!w32_render3d_call(&thread,&a) && a.error==EINVAL);
        puts("PASS fx-anim3d desktop token: no authority without the desktop module, PRESENT_BOXES wire size checked");
    }
    drain_tests();
    retired_background_service();
    assert(!render3d_close(service));rfree(0,service);service=0;
    assert(allocation_calls && !allocations && !physical_bytes && !resident_bytes && !thread.cleanup && !thread.operation);
    assert(job_completions.owner==&worker_task && job_completions.owner_preemptible && owner_sets==1);
    puts("PASS production worker: copied caps/software gate, output fault, bounded stalled queue, allocation refusal, mode generation, process death, zero allocations");
    return 0;
}
