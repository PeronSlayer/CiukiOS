/* Copied worker lifetime/arena/completion regressions, actual production loop.
 * SPDX-License-Identifier: MIT */
#define main frozen_worker_main
#include "render3d_worker_test.c"
#undef main
static bool live_lease=true;
#ifndef Q3PERF3_BASELINE
static bool verify_trim_detached;
#endif
static unsigned controls;
bool display_present_drm_live(uint32_t pid,uint32_t token,uint32_t generation)
{
#ifndef Q3PERF3_BASELINE
    if (verify_trim_detached) assert(!idle_job);
#endif
    return live_lease && process.state==PROC_LIVE && pid==7 && token==1234 && generation==device.generation;
}
int display_present_drm_control(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
    void *data,uint32_t bytes,int (*dispatch)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *))
{ return display_present_drm_live(pid,a->token,a->generation) ? dispatch(s,pid,a,data,bytes,&device) : -EACCES; }
static int client_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out)
{ (void)s;(void)a;*info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION};*out=&controls;return 0; }
static int client_close(void *ctx) { assert(ctx==&controls);return 0; }
static int client_control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{
    assert(ctx==&controls && bytes==a->bytes);
    for (unsigned i=0;i<bytes;i++) assert(((unsigned char *)data)[i]==(unsigned char)(i*37));
    controls++;return 0;
}
/* fx-q3cpu round 3: CONTROL_REF in the caller's thread. The record names
 * one range of the caller's memory (the fixture's single address 1, whose
 * bytes are the record itself); the driver copies it through the
 * transport's copy_from_user. */
static unsigned ref_controls;
static struct ciuki_drm_cmdbuf_ref ref_seen;
static int client_control_ref(void *ctx,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r)
{
    assert(ctx==&controls && r && r->user && service_holder==g_current);
    if (a->bytes) {
        ref_seen=r->ref;
        unsigned char copy[16];
        int e=r->user->read(r->user->ctx,copy,r->ref.command_address,r->ref.command_bytes);
        if (e) return e;
        assert(r->ref.command_bytes==16 && !memcmp(copy,&r->ref,16));
    }
    ref_controls++; a->sequence_lo=99; return 0;
}
static struct ciuki_w32_render3d_args command(uint32_t context,uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_CONTROL,
        .generation=device.generation,.token=1234,.context=context,.bytes=bytes,.address=1};
}
int main(void)
{
    setbuf(stdout,NULL);
    device.width=device.height=64;
    static const struct drm_driver driver={.id=1,.open=client_open,.close=client_close,.control=client_control,
        .control_ref=client_control_ref};
    static const struct render3d_backend backend={.qualified=is_qualified,.drm=&driver};
    service=ralloc(0,sizeof(*service));assert(service);
    struct render3d_host host={.alloc=ralloc,.free=rfree,.now_us=now,.yield=pause_ms};
    render3d_init(service,&host,device.generation,&backend,0,(struct render3d_extent){0});
    uint32_t base=resident_bytes;
    struct ciuki_w32_render3d_args a=command(0,sizeof(struct ciuki_drm_info));
    a.kind=CIUKI_DRM_OPEN;a.width=a.height=64;
    exchange(&a);uint32_t context=a.context;assert(context);
    for (unsigned i=0;i<sizeof(user_memory);i++) user_memory[i]=(unsigned char)(i*37);
    a=command(context,65536);exchange(&a);
#ifndef Q3PERF3_BASELINE
    assert(idle_job);void *arena=idle_job->data;
#endif
    unsigned allocated=allocation_calls,sleeps=sleep_count;
    uint64_t tick=g_ticks;
    for (unsigned i=0;i<2000;i++) { a=command(context,i&1?64:65536);exchange(&a); }
#ifdef Q3PERF3_BASELINE
    assert(controls==2001 && allocation_calls-allocated==4000 && sleep_count-sleeps==2000 && g_ticks-tick==2000);
    printf("Q3PERF3_TRANSPORT baseline calls=2000 allocations=%u polling_ticks=%llu\n",allocation_calls-allocated,(unsigned long long)(g_ticks-tick));
    a=command(context,0);a.kind=CIUKI_DRM_CLOSE;exchange(&a);
    assert(resident_bytes==base);
    assert(!render3d_close(service));rfree(0,service);service=0;
    assert(!resident_bytes && !allocations);return 0;
#else
    assert(controls==2001 && allocation_calls==allocated && idle_job->data==arena);
    assert(sleep_count==sleeps && g_ticks==tick); /* no forced 1 ms per call */
    verify_trim_detached=true;idle_trim();verify_trim_detached=false;
    assert(idle_job && idle_job->data==arena && allocation_calls==allocated);
    puts("Q3PERF3_TRANSPORT after calls=2000 allocations=0 polling_ticks=0");
    fail_read=true;a=command(context,64);w32_render3d_call(&thread,&a);
    assert(a.error==EFAULT && !pending && !staging && !idle_job);fail_read=false;
    a=command(context,64);exchange(&a);
    stop_worker=true;a=command(context,64);w32_render3d_call(&thread,&a);
    assert(a.error==ETIMEDOUT && !pending && !staging && !idle_job);stop_worker=false;
    a=command(context,64);exchange(&a);
    /* fx-q3cpu round 3: CONTROL_REF runs in the calling thread: no job,
     * no arena, no allocation, no worker poll, the service reserved for
     * the control and released after it; the [3d] submit record counts it
     * as direct. A record the caller cannot read is EFAULT; a worker poll
     * holding the service makes the caller wait for it. */
    {
        struct ciuki_drm_cmdbuf_ref r={.command_address=1,.command_bytes=16};
        memcpy(user_memory,&r,sizeof(r));
        unsigned polls=dispatches,sleeps=sleep_count,calls=allocation_calls,before=ref_controls;
        struct wire_job *idle=idle_job;
        submit_steps=(struct submit_steps){0};
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && !a.error && a.sequence_lo==99 && ref_controls==before+1);
        assert(!memcmp(&ref_seen,&r,sizeof(r)) && !service_holder && !service_waiters.owner);
        assert(dispatches==polls && sleep_count==sleeps && allocation_calls==calls && idle_job==idle && !pending && !staging);
        assert(submit_steps.pid==7 && submit_steps.jobs==1 && submit_steps.direct==1);
        a=command(context,0);a.kind=CIUKI_DRM_CONTROL_REF;a.resource=3; /* an event: no record */
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && ref_controls==before+2 && dispatches==polls);
        fail_read=true;a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EFAULT && ref_controls==before+2 && !service_holder);fail_read=false;
        static struct task worker_holder;
        service_holder=&worker_holder; service_waiters.owner=&worker_holder; service_handover=1;
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && service_waits==1 && !service_handover && ref_controls==before+3 && !service_holder);
        a=command(context,sizeof(r)+4);a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EINVAL && ref_controls==before+3);
        live_lease=false;a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EACCES && ref_controls==before+3);live_lease=true;
        puts("CONTROL_REF: caller-thread control, no job/arena/allocation/poll, service reserved and released, waits for a poll holding it, EFAULT/EINVAL/EACCES PASS");
    }
    a=command(context,0);a.kind=CIUKI_DRM_CLOSE;exchange(&a);
    assert(!service->drm && !idle_job && resident_bytes==base);

    /* The caller may die after dequeue, before the worker finishes. Its
     * copied arena stays charged until the worker drops the final ref. */
    struct wire_job *j=ralloc(0,sizeof(*j));assert(j);memset(j,0,sizeof(*j));
    j->refs=2;j->data=ralloc(0,4096);j->capacity=4096;staging=j;
    uint32_t retained=resident_bytes;
    cleanup(j);assert(!staging && j->refs==1 && resident_bytes==retained);
    j->error=-ECANCELED;j->done=true;drop(j);assert(resident_bytes==base);

    a=command(0,sizeof(struct ciuki_drm_info));a.kind=CIUKI_DRM_OPEN;a.width=a.height=64;exchange(&a);
    assert(idle_job);live_lease=false;w32_render3d_poll();
    assert(!idle_job && !service->drm && resident_bytes==base);
    assert(!render3d_close(service));rfree(0,service);service=0;
    assert(!resident_bytes && !allocations);
    puts("Copied DRM worker: 2000 resident calls, zero allocations/timer ticks after warmup; bad copy, deadline, in-flight cancellation, close/revoke release PASS");
#endif
}
