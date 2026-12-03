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
#ifndef Q3PERF3_BASELINE
/* fx-anim3d: the display module's desktop authority (display_drawable.c's
 * display_desktop_drm_live/_control, the supervisor desktop's presentable
 * grant), modelled by desktop_grant. */
static bool desktop_grant;
static unsigned desktop_controls;
bool display_desktop_drm_live(uint32_t pid,uint32_t token,uint32_t generation)
{
    return desktop_grant && process.state==PROC_LIVE && pid==7 && token==CIUKI_DRM_DESKTOP_TOKEN &&
        generation==device.generation;
}
int display_desktop_drm_control(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
    void *data,uint32_t bytes,int (*dispatch)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *))
{
    if (!display_desktop_drm_live(pid,a->token,a->generation)) return -EACCES;
    desktop_controls++; return dispatch(s,pid,a,data,bytes,&device);
}
#endif
static int client_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out)
{ (void)s;(void)a;*info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION};*out=&controls;return 0; }
static int client_close(void *ctx) { assert(ctx==&controls);return 0; }
#ifndef Q3PERF3_BASELINE
static unsigned control_hooks;
#endif
static int client_control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{
    assert(ctx==&controls && bytes==a->bytes);
#ifndef Q3PERF3_BASELINE
    /* fx-q3cpu round 4: CONTROL runs in the calling thread, inside the
     * service reservation, on the direct buffer, with the stop hook set. */
    assert(service_holder==g_current && data!=user_memory);
    if (thread.cleanup==direct_cleanup && thread.operation) control_hooks++;
#endif
    for (unsigned i=0;i<bytes;i++) assert(((unsigned char *)data)[i]==(unsigned char)(i*37));
#ifndef Q3PERF3_BASELINE
    /* fx-q3cpu round 5: command 7 writes a reply into its record's head. */
    if (a->resource==7 && bytes>=8) memcpy(data,"REPLY-07",8);
#endif
    controls++;return 0;
}
#ifndef Q3PERF3_BASELINE
/* fx-q3cpu round 5: the family's out_size (drm.h control_out). */
static uint32_t client_reply(uint32_t command,const void *record,uint32_t bytes)
{ (void)record; return command==7 ? (bytes<8 ? bytes : 8) : 0; }
static unsigned plane_presents;
static uint32_t plane_seen;
static int client_present_plane(void *ctx,const struct fb_device *fb,uint32_t plane)
{ assert(ctx==&controls && fb); plane_presents++; plane_seen=plane; return 0; }
#endif
/* fx-q3cpu round 3: CONTROL_REF in the caller's thread. The record names
 * one range of the caller's memory (the fixture's single address 1, whose
 * bytes are the record itself); the driver copies it through the
 * transport's copy_from_user. */
static unsigned ref_controls;
static struct ciuki_drm_cmdbuf_ref ref_seen;
#ifndef Q3PERF3_BASELINE
/* fx-q3cpu round 5: a ciuki_drm_ioctl_ref. The argument arrives already
 * copied (kernel memory, not the caller's); the data range is read and
 * written through the transport's copy_from_user/copy_to_user; command 7
 * writes a reply into the argument. */
static unsigned ioctl_refs;
static int client_ioctl_ref(struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r)
{
    assert(r->record_bytes==sizeof(r->ioctl) && r->argument_bytes==r->ioctl.argument_bytes);
    unsigned char *arg=r->argument;
    assert(!r->argument_bytes || (arg && (arg<user_memory || arg>=user_memory+sizeof(user_memory))));
    for (uint32_t i=0;i<r->argument_bytes;i++) assert(arg[i]==(unsigned char)(0xa0+i));
    if (r->ioctl.data_bytes) {
        unsigned char data[64];
        assert(r->ioctl.data_bytes<=sizeof(data));
        int e=r->user->read(r->user->ctx,data,r->ioctl.data_address,r->ioctl.data_bytes);
        if (e) return e;
        for (uint32_t i=0;i<r->ioctl.data_bytes;i++) assert(data[i]==(unsigned char)(0x50+i));
        for (uint32_t i=0;i<r->ioctl.data_bytes;i++) data[i]^=0xff;
        e=r->user->write(r->user->ctx,r->ioctl.data_address,data,r->ioctl.data_bytes);
        if (e) return e;
    }
    if (a->resource==7 && r->argument_bytes>=8) memcpy(arg,"REPLY-07",8);
    ioctl_refs++; return 0;
}
#endif
static int client_control_ref(void *ctx,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r)
{
    assert(ctx==&controls && r && r->user && service_holder==g_current);
#ifndef Q3PERF3_BASELINE
    if (a->bytes==sizeof(struct ciuki_drm_ioctl_ref)) return client_ioctl_ref(a,r);
#endif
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
#ifndef Q3PERF3_BASELINE
static void revoke_requests(void) { render3d_service_revoked(service); }
static void reset_request_tests(uint32_t context)
{
    for (unsigned i=0;i<64;i++) user_memory[i]=(unsigned char)(i*37);
    unsigned before=controls;
    uint32_t epoch=request_epoch;
    after_user_read=revoke_requests;
    struct ciuki_w32_render3d_args a=command(context,64);
    w32_render3d_call(&thread,&a);
    assert(a.error==EIO && !a.result && controls==before && request_epoch==epoch+1 && !service_holder);
    a=command(context,64); exchange(&a); assert(controls==++before);
    struct task holder={0};
    service_holder=&holder; service_waiters.owner=&holder; service_handover=1;
    before_service_handover=revoke_requests;
    a=command(context,64); w32_render3d_call(&thread,&a);
    assert(a.error==EIO && !a.result && controls==before && !service_holder && !service_handover);
    a=command(context,64); exchange(&a); assert(controls==++before);
    before_worker_poll=revoke_requests;
    a=command(0,sizeof(struct ciuki_drm_info)); a.kind=CIUKI_DRM_QUERY; a.width=a.height=64;
    w32_render3d_call(&thread,&a);
    assert(a.error==EIO && !a.result && !before_worker_poll && !pending && !staging && controls==before);
    /* The real retirement calls the built-in transport hook, even while
     * the mode/lease tokens stay unchanged. */
    epoch=request_epoch;
    service->quarantined=service->faulted=true; service->admission=false;
    assert(!render3d_reset_retire(service) && request_epoch==epoch+1 && !service->drm && !service->backend);
    request_epoch=UINT32_MAX-1;
    revoke_requests();
    assert(request_epoch==UINT32_MAX);
    revoke_requests();
    a=command(context,64); w32_render3d_call(&thread,&a);
    assert(a.error==EIO && !a.result && request_epoch==UINT32_MAX && controls==before);
    puts("reset request epoch: copied control, service waiter and queued worker request refused before dispatch; fresh calls and real retirement PASS");
}
#endif
int main(void)
{
    setbuf(stdout,NULL);
    device.width=device.height=64;
    static const struct drm_driver driver={.id=1,.open=client_open,.close=client_close,.control=client_control,
        .control_ref=client_control_ref
#ifndef Q3PERF3_BASELINE
        ,.control_out=client_reply,.present_plane=client_present_plane
#endif
        };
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
    /* fx-q3cpu round 4: the OPEN job's arena stays the worker's; CONTROL
     * copies into the direct buffer, allocated once and retained. */
    assert(idle_job && direct_cache.data && direct_cache.capacity==65536);
    void *arena=idle_job->data,*buffer=direct_cache.data;
    unsigned polls=dispatches;
    submit_steps=(struct submit_steps){0};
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
    assert(controls==2001 && allocation_calls==allocated && idle_job->data==arena && direct_cache.data==buffer);
    assert(sleep_count==sleeps && g_ticks==tick); /* no forced 1 ms per call */
    /* fx-q3cpu round 4: no worker poll at all, every control counted as
     * direct, the stop hook set inside each and cleared after it. */
    assert(dispatches==polls && control_hooks==2001 && !thread.cleanup && !thread.operation);
    assert(submit_steps.pid==7 && submit_steps.jobs==2000 && submit_steps.direct==2000 && !submit_steps.wake);
    verify_trim_detached=true;idle_trim();verify_trim_detached=false;
    assert(idle_job && idle_job->data==arena && allocation_calls==allocated);
    direct_trim(); /* a DRM client is open: the buffer stays */
    assert(direct_cache.data==buffer && allocation_calls==allocated);
    puts("Q3PERF3_TRANSPORT after calls=2000 allocations=0 polling_ticks=0 worker_polls=0");
    fail_read=true;a=command(context,64);w32_render3d_call(&thread,&a);
    assert(a.error==EFAULT && !a.result && controls==2001 && direct_cache.data==buffer && !thread.cleanup);
    assert(!pending && !staging && idle_job);fail_read=false;
    a=command(context,64);exchange(&a);
    /* The deadline of a job the worker never takes: CONTROL no longer is
     * one, a presentation still is. */
    stop_worker=true;a=command(context,0);a.kind=CIUKI_DRM_PRESENT;
    w32_render3d_call(&thread,&a);
    assert(a.error==ETIMEDOUT && !pending && !staging && !idle_job);stop_worker=false;
    a=command(context,64);exchange(&a);
    /* A worker poll holding the service makes a CONTROL wait for it; a
     * revoked lease refuses it after the copy; both give the buffer back. */
    {
        static struct task poll_holder;
        unsigned waits=service_waits,before=controls;
        service_holder=&poll_holder; service_waiters.owner=&poll_holder; service_handover=1;
        a=command(context,64);w32_render3d_call(&thread,&a);
        assert(a.result==1 && service_waits==waits+1 && !service_handover && controls==before+1 && !service_holder);
        live_lease=false;a=command(context,64);w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EACCES && controls==before+1 && direct_cache.data==buffer);live_lease=true;
        /* A second caller that finds the buffer taken uses its own, freed
         * after the control because one is retained already. */
        struct direct_buffer held; assert(!direct_take(&held,64) && held.data==buffer && !direct_cache.data);
        unsigned calls=allocation_calls; uint32_t charged=resident_bytes;
        a=command(context,64);w32_render3d_call(&thread,&a);
        assert(a.result==1 && controls==before+2 && allocation_calls==calls+1 && resident_bytes==charged+PAGE_SIZE);
        assert(direct_cache.data && direct_cache.data!=buffer && direct_cache.capacity==64);
        direct_give(&held); /* one is retained already: the first is freed */
        assert(!held.data && direct_cache.capacity==64 && resident_bytes==charged+PAGE_SIZE-(65536+PAGE_SIZE));
        buffer=direct_cache.data;
        puts("CONTROL: every family's control in the caller's thread, one copy into a retained buffer, waits for a poll holding the service, EFAULT/EACCES give it back PASS");
    }
    /* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 2): the reply a
     * family writes into its CONTROL record reaches the caller, as Linux
     * v6.1.100 drm_ioctl copies out_size bytes of kdata back after the
     * handler: exactly the family's control_out bytes, at the record's
     * head; a record without reply bytes is not written; a failing copy
     * back is EFAULT. Before round 5 the caller kept its own bytes. */
    {
        for (unsigned i=0;i<64;i++) user_memory[i]=(unsigned char)(i*37);
        unsigned before=controls;
        a=command(context,64);a.resource=7;w32_render3d_call(&thread,&a);
        assert(a.result==1 && !a.error && controls==before+1 && !memcmp(user_memory,"REPLY-07",8));
        for (unsigned i=8;i<64;i++) assert(user_memory[i]==(unsigned char)(i*37));
        for (unsigned i=0;i<64;i++) user_memory[i]=(unsigned char)(i*37);
        a=command(context,64);a.resource=3;w32_render3d_call(&thread,&a);
        assert(a.result==1 && controls==before+2);
        for (unsigned i=0;i<64;i++) assert(user_memory[i]==(unsigned char)(i*37));
        fail_write=true;a=command(context,64);a.resource=7;w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EFAULT && controls==before+3 && !service_holder);fail_write=false;
        puts("CONTROL reply: the family's control_out bytes of the record come back after the control (Linux drm_ioctl out_size), none without, EFAULT when the copy back fails PASS");
    }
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
        unsigned waited=service_waits;
        service_holder=&worker_holder; service_waiters.owner=&worker_holder; service_handover=1;
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && service_waits==waited+1 && !service_handover && ref_controls==before+3 && !service_holder);
        a=command(context,sizeof(r)+4);a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EINVAL && ref_controls==before+3);
        live_lease=false;a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EACCES && ref_controls==before+3);live_lease=true;
        puts("CONTROL_REF: caller-thread control, no job/arena/allocation/poll, service reserved and released, waits for a poll holding it, EFAULT/EINVAL/EACCES PASS");
    }
    /* fx-q3cpu round 5 (item 1): CONTROL_REF with a ciuki_drm_ioctl_ref
     * (rage128, radeon, unichrome, nouveau): the record at one address, the
     * argument at another (copied once by the transport, its reply copied
     * back), the data range at a third (copied by the port through the
     * transport's copy_from_user/copy_to_user). */
    {
        enum { RECORD=1, ARGUMENT=1+64, DATA=1+128 };
        struct ciuki_drm_ioctl_ref r={ARGUMENT,24,DATA,16};
        memset(user_memory,0,256); memcpy(user_memory+RECORD-1,&r,sizeof(r));
        for (unsigned i=0;i<24;i++) user_memory[ARGUMENT-1+i]=(unsigned char)(0xa0+i);
        for (unsigned i=0;i<16;i++) user_memory[DATA-1+i]=(unsigned char)(0x50+i);
        unsigned polls=dispatches,before=ioctl_refs;
        submit_steps=(struct submit_steps){0};
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=7;a.address=RECORD;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && !a.error && ioctl_refs==before+1 && dispatches==polls && !service_holder);
        assert(!memcmp(user_memory+ARGUMENT-1,"REPLY-07",8));
        for (unsigned i=8;i<24;i++) assert(user_memory[ARGUMENT-1+i]==(unsigned char)(0xa0+i));
        for (unsigned i=0;i<16;i++) assert(user_memory[DATA-1+i]==(unsigned char)((0x50+i)^0xff));
        assert(submit_steps.direct==1 && !thread.cleanup && !thread.operation);
        /* No reply for another command; no argument at all. */
        for (unsigned i=0;i<24;i++) user_memory[ARGUMENT-1+i]=(unsigned char)(0xa0+i);
        for (unsigned i=0;i<16;i++) user_memory[DATA-1+i]=(unsigned char)(0x50+i);
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=3;a.address=RECORD;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && ioctl_refs==before+2 && user_memory[ARGUMENT-1]==0xa0);
        r=(struct ciuki_drm_ioctl_ref){0,0,0,0}; memcpy(user_memory+RECORD-1,&r,sizeof(r));
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=7;a.address=RECORD;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && ioctl_refs==before+3);
        /* Bounds and faults: an argument above CIUKI_DRM_IOCTL_ARGUMENT_MAX
         * is EINVAL before any copy; an unreadable argument or data range
         * EFAULT; nothing is left reserved or hooked. */
        r=(struct ciuki_drm_ioctl_ref){ARGUMENT,CIUKI_DRM_IOCTL_ARGUMENT_MAX+1,0,0}; memcpy(user_memory+RECORD-1,&r,sizeof(r));
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=7;a.address=RECORD;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EINVAL && ioctl_refs==before+3);
        r=(struct ciuki_drm_ioctl_ref){0xfffffff0u,24,0,0}; memcpy(user_memory+RECORD-1,&r,sizeof(r));
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=7;a.address=RECORD;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EFAULT && ioctl_refs==before+3 && !service_holder && !thread.cleanup);
        r=(struct ciuki_drm_ioctl_ref){ARGUMENT,24,0xfffffff0u,16}; memcpy(user_memory+RECORD-1,&r,sizeof(r));
        for (unsigned i=0;i<24;i++) user_memory[ARGUMENT-1+i]=(unsigned char)(0xa0+i);
        a=command(context,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=7;a.address=RECORD;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EFAULT && ioctl_refs==before+3 && !service_holder);
        puts("CONTROL_REF ioctl record: argument copied once and its reply copied back, data range through copy_from_user/copy_to_user, no worker poll, EINVAL/EFAULT bounds PASS");
    }
    /* fx-q3cpu round 5 (item 3): PRESENT_PLANE, bytes 0, passes the wire
     * check and reaches the driver's present_plane (it was EINVAL before
     * the driver ever saw it: render3d_wire_valid had no case for it);
     * with a payload it is still refused. */
    {
        unsigned before=plane_presents;
        a=command(context,0);a.kind=CIUKI_DRM_PRESENT_PLANE;a.resource=CIUKI_DRM_BACK;a.address=0;
        exchange(&a);
        assert(a.result==1 && !a.error && plane_presents==before+1 && plane_seen==CIUKI_DRM_BACK);
        a=command(context,4);a.kind=CIUKI_DRM_PRESENT_PLANE;a.resource=CIUKI_DRM_FRONT;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EINVAL && plane_presents==before+1);
        struct ciuki_w32_render3d_args v={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_PRESENT_PLANE,.resource=CIUKI_DRM_FRONT};
        assert(render3d_wire_valid(&v)); v.bytes=4; assert(!render3d_wire_valid(&v));
        puts("PRESENT_PLANE: accepted by the wire check with no payload, reaches present_plane; a payload is EINVAL PASS");
    }
    a=command(context,0);a.kind=CIUKI_DRM_CLOSE;exchange(&a);
    assert(!service->drm && !idle_job && !direct_cache.data && resident_bytes==base);
    /* fx-anim3d round 2 (after the fx-q3cpu merge): the desktop's animation
     * client sends Mesa savage's command buffers as CONTROL_REF (and CONTROL)
     * in the calling thread like every client. Its authority there is the
     * display module's desktop grant, as on the worker; a lease's token
     * cannot drive it, and a revoked grant refuses it. Before this the
     * direct path knew only the lease and the drawable and refused every
     * desktop control with EACCES. */
    {
        desktop_grant=true;
        a=command(0,sizeof(struct ciuki_drm_info));a.kind=CIUKI_DRM_OPEN;a.width=a.height=64;
        a.token=CIUKI_DRM_DESKTOP_TOKEN;exchange(&a);
        uint32_t dc=a.context; assert(dc && service->drm);
        unsigned polls=dispatches,before=controls,refs=ref_controls,seen=desktop_controls;
        submit_steps=(struct submit_steps){0};
        for (unsigned i=0;i<64;i++) user_memory[i]=(unsigned char)(i*37);
        a=command(dc,64);a.token=CIUKI_DRM_DESKTOP_TOKEN;w32_render3d_call(&thread,&a);
        assert(a.result==1 && !a.error && controls==before+1 && desktop_controls==seen+1 && dispatches==polls);
        struct ciuki_drm_cmdbuf_ref r={.command_address=1,.command_bytes=16};
        memcpy(user_memory,&r,sizeof(r));
        a=command(dc,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;a.token=CIUKI_DRM_DESKTOP_TOKEN;
        w32_render3d_call(&thread,&a);
        assert(a.result==1 && !a.error && ref_controls==refs+1 && desktop_controls==seen+2);
        assert(dispatches==polls && !service_holder && submit_steps.direct==2);
        a=command(dc,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;   /* the lease's token */
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EACCES && ref_controls==refs+1);
        desktop_grant=false;
        a=command(dc,sizeof(r));a.kind=CIUKI_DRM_CONTROL_REF;a.resource=1;a.token=CIUKI_DRM_DESKTOP_TOKEN;
        w32_render3d_call(&thread,&a);
        assert(!a.result && a.error==EACCES && ref_controls==refs+1 && desktop_controls==seen+2 && !service_holder);
        desktop_grant=true;
        a=command(dc,0);a.kind=CIUKI_DRM_CLOSE;a.token=CIUKI_DRM_DESKTOP_TOKEN;exchange(&a);
        assert(!service->drm && !idle_job && !direct_cache.data && resident_bytes==base);
        desktop_grant=false;
        puts("fx-anim3d desktop client: CONTROL and CONTROL_REF in the caller's thread under the desktop grant, lease token and revoked grant EACCES PASS");
    }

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
    live_lease=true;
    a=command(0,sizeof(struct ciuki_drm_info));a.kind=CIUKI_DRM_OPEN;a.width=a.height=64;exchange(&a);
    reset_request_tests(a.context);
    live_lease=false;w32_render3d_poll();
    assert(!idle_job && !service->drm && resident_bytes==base);
    assert(!render3d_close(service));rfree(0,service);service=0;
    assert(!resident_bytes && !allocations);
    puts("Copied DRM transport: 2000 resident caller-thread controls, zero allocations/timer ticks/worker polls after warmup; bad copy, worker deadline, in-flight cancellation, close/revoke release PASS");
#endif
}
