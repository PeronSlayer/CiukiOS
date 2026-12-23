/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/render3d_transport.h" /* fx-legacydrm round 5: the AGES wire check */
struct model { unsigned queries,opens,closes,reserves,unreserves,controls,transfers,presents,plane; bool qualified,stuck; int busy; };
/* fx-q3exit: the other thread that runs while a driver's close blocks (the
 * trial's attempt marker writes), once per armed close. */
static void (*during_close)(void);
static void *allocate(void *x,size_t n) { (void)x; return calloc(1,n); }
static void deallocate(void *x,void *p) { (void)x; free(p); }
static bool qualified(void *x,uint32_t g) { return ((struct model *)x)->qualified && g==7; }
static int reserve(void *x) { ((struct model *)x)->reserves++; return 0; }
static void unreserve(void *x) { ((struct model *)x)->unreserves++; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    struct model *m=s->device; if(a->kind==CIUKI_DRM_QUERY) { m->queries++;*p=NULL; } else { m->opens++; *p=m; }
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.generation=7,.width=a->width,.height=a->height}; return 0;
}
static int close_device(void *p) {
    struct model *m=p; if(m->stuck) return -5;
    if(m->busy) return m->busy;
    if(during_close) { void (*other)(void)=during_close; during_close=0; other(); }
    m->closes++; return 0;
}
static int during_control_result=1;
static struct render3d_service *control_service;
static int control(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    (void)data; (void)bytes; ((struct model *)p)->controls++; a->sequence_lo=42;
    /* fx-q3exit: an accelerator stop's close while the caller's thread is
     * inside a control (the caller's-thread CONTROL of fx-q3cpu). */
    if(control_service) { during_control_result=drm_close_service(control_service); control_service=0; }
    return 0;
}
static int transfer(void *p,uint32_t f,uint32_t at,void *data,uint32_t n,bool w) {
    (void)f; (void)at; (void)data; (void)n; (void)w; ((struct model *)p)->transfers++; return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)fb; ((struct model *)p)->presents++; return 0; }
static int present_plane(void *p,const struct fb_device *fb,uint32_t plane) {
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    ((struct model *)p)->plane=plane;return present(p,fb);
}
static bool gone(uint32_t p,uint32_t t,uint32_t g) { (void)p; (void)t; (void)g; return false; }
/* fx-q3exit: what the other thread sees during the close. */
static struct render3d_service *closing_service;
static struct ciuki_w32_render3d_args closing_open,closing_control,closing_query;
static const struct fb_device *closing_fb;
static int closing_results[6];
static bool live(uint32_t p,uint32_t t,uint32_t g) { (void)p; (void)t; (void)g; return true; }
static int poll_close_result=1;
static int poll_device(void *p) { (void)p; poll_close_result=drm_close_service(closing_service); return 0; }
static int failed_poll(void *p) { (void)p; return -EIO; }   /* fx-q3exit round 2: the driver saw a fault */
static void second_closer(void) {
    struct ciuki_drm_info info;
    struct render3d_service *s=closing_service;
    closing_results[0]=drm_close_service(s);                       /* the accelerator stop's render3d_close */
    bool quarantined=s->quarantined;
    drm_reap(s,gone);                                              /* the display worker's reap */
    closing_results[1]=s->quarantined!=quarantined || !s->admission;
    closing_results[2]=drm_dispatch(s,10,&closing_control,NULL,0,closing_fb,true);   /* the game's late control */
    closing_results[3]=drm_dispatch(s,10,&closing_open,&info,sizeof(info),closing_fb,true);
    closing_results[4]=drm_dispatch(s,11,&closing_query,&info,sizeof(info),closing_fb,false);
    struct ciuki_w32_render3d_args close=closing_control; close.kind=CIUKI_DRM_CLOSE;
    closing_results[5]=drm_dispatch(s,10,&close,NULL,0,closing_fb,true);
}
/* fx-q3exit round 3 (review finding 1): the reap's lease validation can
 * sleep (display_present_drm_live takes the lease mutex); meanwhile an
 * accelerator stop closes the client in another thread. The callback stands
 * for that thread: it closes the client, then answers. */
static struct render3d_service *lease_service;
static int lease_close_result=1;
static unsigned lease_calls, polls;
static bool lease_close_then_live(uint32_t p,uint32_t t,uint32_t g) {
    (void)p; (void)t; (void)g; lease_calls++;
    lease_close_result=drm_close_service(lease_service); return true;
}
static bool lease_close_then_dead(uint32_t p,uint32_t t,uint32_t g) {
    (void)p; (void)t; (void)g; lease_calls++;
    lease_close_result=drm_close_service(lease_service); return false;
}
static int counted_poll(void *p) { (void)p; polls++; return 0; }
/* fx-q3submit: a family's drain (drm.h drm_driver drain). */
static unsigned drains; static int drain_answer;
static int counted_drain(void *p) { (void)p; drains++; return drain_answer; }
/* fx-q3exit round 3 (review finding 2): an owner whose heap is claimed and
 * mapped by the reserve and retired by the teardown's detach (Savage:
 * release_claims revokes the heap alias). The driver's open captures the
 * mapping, blocks (mesa_open's AGP and shadow attempt marker writes: the
 * hook stands for the thread that runs meanwhile) and then zeroes the heap
 * through it, as mesa_open's offscreen fills do. */
struct owner { unsigned reserves,unreserves,opens,closes,detaches; unsigned char *heap; bool stuck; };
static void (*during_open)(void), (*during_reserve)(void), (*during_detach)(void);
static bool owner_qualified(void *x,uint32_t g) { (void)x; return g==7; }
static int owner_reserve(void *x) {
    struct owner *o=x; o->reserves++;
    if(!o->heap) o->heap=calloc(1,4096);
    if(during_reserve) { void (*other)(void)=during_reserve; during_reserve=0; other(); }
    return o->heap ? 0 : -ENOMEM;
}
static void owner_unreserve(void *x) { ((struct owner *)x)->unreserves++; }
static void owner_detach(struct render3d_service *s,void *x) {
    (void)s; struct owner *o=x; o->detaches++;
    if(during_detach) { void (*other)(void)=during_detach; during_detach=0; other(); }
    free(o->heap); o->heap=0;   /* the claims released, the alias revoked */
}
static int owner_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    struct owner *o=s->device;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.generation=7,.width=a->width,.height=a->height};
    if(a->kind==CIUKI_DRM_QUERY) { *p=NULL; return 0; }
    unsigned char *heap=o->heap;
    if(!heap) return -ENODEV;
    if(during_open) { void (*other)(void)=during_open; during_open=0; other(); }
    memset(heap,0,4096);
    o->opens++; *p=o; return 0;
}
static int owner_close(void *p) { struct owner *o=p; if(o->stuck) return -EIO; o->closes++; return 0; }
static struct render3d_service *owner_service;
static int teardown_result=1, nested_open_result=1, nested_yield_result=1;
static bool nested_owned=true, nested_desktop=true;
static struct ciuki_w32_render3d_args nested_open;
static const struct fb_device *nested_fb;
static void teardown(void) { teardown_result=render3d_close(owner_service); }
static void lose_device(void) { render3d_device_lost(owner_service); }
static void lose_device_stuck(void) { ((struct owner *)owner_service->device)->stuck=true; render3d_device_lost(owner_service); }
/* fx-revokebusy: fbdev.c's mode change in progress (fbdev_change_pending),
 * and what another thread sees of drm.c's transaction count meanwhile. */
static bool change_model;
bool fbdev_change_pending(void) { return change_model; }
static uint32_t seen_live=99, seen_started;
static void observe(void) { seen_live=drm_transactions(&seen_started); }
static void observe_then_change(void) { observe(); change_model=true; }
static void open_during_teardown(void) {
    struct ciuki_drm_info info;
    nested_open_result=drm_dispatch(owner_service,10,&nested_open,&info,sizeof(info),nested_fb,true);
    nested_yield_result=drm_yield_desktop(owner_service,"context");
    nested_owned=drm_client_owned(owner_service,10);
    nested_desktop=drm_client_desktop(owner_service);
    drm_reap(owner_service,lease_close_then_dead);
}
/* fx-legacydrm: CIUKI_DRM_WAIT_VBLANK (drm_wait_vblank). */
static unsigned unlocked_calls, wait_calls, wait_seen_unlocked;
static int wait_close_result=1;
static struct render3d_service *wait_service;
static void unlocked(void *ctx) { assert(ctx==&unlocked_calls); unlocked_calls++; }
static int wait_op(void *p,struct ciuki_drm_wait_vblank *w) {
    (void)p; wait_calls++; wait_seen_unlocked=unlocked_calls;
    /* A close while the client sleeps in its wait is refused (a user). */
    wait_close_result=drm_close_service(wait_service);
    assert(wait_service->drm_users==1);
    w->sequence+=5; w->tval_sec=1; w->tval_usec=2;
    return 0;
}
static void wait_vblank_tests(void) {
    struct model m={.qualified=true};
    struct drm_driver d={.id = 1, .open = open_device, .close = close_device, .control = control,
        .transfer = transfer, .present = present};
    const struct render3d_backend b={.drm=&d,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    s->backend=&b; s->device=&m; s->generation=7; s->admission=true;
    s->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    wait_service=s;
    struct fb_device fb={.width=640,.height=480,.generation=7}; struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,
        .generation=7,.width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && a.context);
    struct ciuki_w32_render3d_args v={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_WAIT_VBLANK,.token=4,.generation=7,
        .context=a.context,.bytes=sizeof(struct ciuki_drm_wait_vblank)};
    struct ciuki_drm_wait_vblank w={1,2,0,0};
    /* Without the family's wait: EOPNOTSUPP, the caller's reservation released once. */
    assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EOPNOTSUPP && unlocked_calls==1 && !s->drm_users);
    d.wait_vblank=wait_op;
    /* Another process, token, context, generation or the desktop's token: EACCES. */
    assert(drm_wait_vblank(s,11,&v,&w,unlocked,&unlocked_calls)==-EACCES && unlocked_calls==2);
    v.context++; assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES); v.context--;
    v.token=5; assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES); v.token=4;
    v.generation=8; assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES); v.generation=7;
    v.token=CIUKI_DRM_DESKTOP_TOKEN; assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES); v.token=4;
    s->quarantined=true; assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES); s->quarantined=false;
    assert(unlocked_calls==7 && !wait_calls && !s->drm_users);
    /* The wait: after the reservation is released, under a user reference
     * that refuses a close meanwhile; the reply is the driver's. */
    assert(!drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls));
    assert(wait_calls==1 && wait_seen_unlocked==8 && unlocked_calls==8 && wait_close_result==-EBUSY);
    assert(w.sequence==7 && w.tval_sec==1 && w.tval_usec==2 && !s->drm_users && s->drm);
    /* A client being closed (the exclusion held): EACCES, nothing called. */
    s->drm_exclusive=true;
    assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES && wait_calls==1 && unlocked_calls==9);
    s->drm_exclusive=false;
    a.kind=CIUKI_DRM_CLOSE; a.bytes=0; assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && !s->drm);
    assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EACCES && wait_calls==1);
    /* A short-circuited pause/recovery error still releases the caller's
     * service reservation exactly once, without entering the driver. */
    unsigned before=unlocked_calls;
    s->drm_paused=true;s->admission=false;
    assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EAGAIN && unlocked_calls==before+1 && wait_calls==1);
    s->drm_paused=false;s->recovery_pending=s->recovery_attempting=true;
    assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EAGAIN && unlocked_calls==before+2 && wait_calls==1);
    s->recovery_attempting=false;s->recovery_failed=true;
    assert(drm_wait_vblank(s,10,&v,&w,unlocked,&unlocked_calls)==-EIO && unlocked_calls==before+3 && wait_calls==1);
    free(s);
    puts("fx-legacydrm DRM framework: WAIT_VBLANK on the caller's own client only, the reservation released before "
         "the wait, a close refused while the client waits, EOPNOTSUPP without the family's wait PASS");
}

/* fx-legacydrm round 5: CIUKI_DRM_AGES (drm_ages), under the caller's
 * reservation: the caller's own client only, the driver's record checked. */
static unsigned ages_calls;
static uint32_t ages_count=4;
static int ages_op(void *p,struct ciuki_drm_ages *g) {
    (void)p; ages_calls++;
    assert(!g->count && !g->age[0]);   /* a zeroed record */
    g->count=ages_count; for(unsigned i=0;i<4;i++) g->age[i]=10+i;
    return 0;
}
static void ages_tests(void) {
    struct model m={.qualified=true};
    struct drm_driver d={.id = 1, .open = open_device, .close = close_device, .control = control,
        .transfer = transfer, .present = present};
    const struct render3d_backend b={.drm=&d,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    s->backend=&b; s->device=&m; s->generation=7; s->admission=true;
    s->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    struct fb_device fb={.width=640,.height=480,.generation=7}; struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,
        .generation=7,.width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && a.context);
    struct ciuki_w32_render3d_args v={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_AGES,.token=4,.generation=7,
        .context=a.context,.bytes=sizeof(struct ciuki_drm_ages)};
    struct ciuki_drm_ages g;
    memset(&g,0xff,sizeof(g));
    assert(drm_ages(s,10,&v,&g)==-EOPNOTSUPP && !g.count && !g.age[0]);   /* zeroed answer */
    assert(drm_ages(s,10,&v,NULL)==-EINVAL);
    d.ages=ages_op;
    assert(drm_ages(s,11,&v,&g)==-EACCES);
    v.context++; assert(drm_ages(s,10,&v,&g)==-EACCES); v.context--;
    v.token=5; assert(drm_ages(s,10,&v,&g)==-EACCES); v.token=4;
    v.generation=8; assert(drm_ages(s,10,&v,&g)==-EACCES); v.generation=7;
    v.token=CIUKI_DRM_DESKTOP_TOKEN; assert(drm_ages(s,10,&v,&g)==-EACCES); v.token=4;
    s->quarantined=true; assert(drm_ages(s,10,&v,&g)==-EACCES); s->quarantined=false;
    assert(!ages_calls);
    assert(!drm_ages(s,10,&v,&g) && ages_calls==1 && g.count==4 && g.age[0]==10 && g.age[3]==13 && !g.age[4]);
    ages_count=CIUKI_DRM_AGES_MAX+1;   /* a driver overrunning the record: refused, nothing returned */
    assert(drm_ages(s,10,&v,&g)==-EIO && !g.count && !g.age[0]);
    ages_count=4;
    a.kind=CIUKI_DRM_CLOSE; a.bytes=0; assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && !s->drm);
    assert(drm_ages(s,10,&v,&g)==-EACCES && ages_calls==2);
    /* The transport's wire check admits exactly one record. */
    struct ciuki_w32_render3d_args w=v; w.address=0x1000;
    assert(render3d_wire_valid(&w)); w.bytes=16; assert(!render3d_wire_valid(&w));
    free(s);
    puts("fx-legacydrm round 5 DRM framework: AGES of the caller's own client only, a zeroed record, the driver's "
         "count bounded, EOPNOTSUPP without the family's ages, one record on the wire PASS");
}

/* fx-gpuhist round 19 (decision 1): the window clip hand-over and the window_open marker of an OPEN. */
static unsigned clip_hook_calls, clip_hook_count;
static bool open_saw_window;
static int clip_hook_result;
static int window_open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    open_saw_window=s->window_open;
    return open_device(s,a,i,p);
}
static bool clip_wanted_xvmc(const struct ciuki_w32_render3d_args *a)
{ return a->kind==CIUKI_DRM_CONTROL_REF && a->resource==CIUKI_DRM_IOCTL_XVMC; }
static int clip_hook(void *p,const struct render3d_window *w) {
    assert(p);
    clip_hook_calls++; clip_hook_count=w->count; return clip_hook_result;
}
static void window_clip_tests(void) {
    struct model m={.qualified=true};
    struct drm_driver d={.id = 1, .open = window_open_device, .close = close_device, .control = control,
        .transfer = transfer, .present = present};
    struct render3d_backend b={.drm=&d,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    s->backend=&b; s->device=&m; s->generation=7; s->admission=true;
    s->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    struct fb_device fb={.width=640,.height=480,.generation=7}; struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,
        .generation=7,.width=320,.height=240,.bytes=sizeof(info)};
    struct render3d_window w={.x=40,.y=30,.count=1,.box={{40,30,360,270}}};
    assert(!drm_window_clip_wanted(s,NULL) && !drm_window_clip_wanted(NULL,NULL) && !drm_window_clip_wanted(s,&a));
    /* a window drawable's OPEN (not the lease, not the desktop's token) marks itself; the lease's and the desktop's do not */
    open_saw_window=false;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && open_saw_window && !s->window_open);
    assert(drm_window_clip(s,10,&a,&w)==-EOPNOTSUPP && !clip_hook_calls);             /* no hook */
    b.drm_window_clip=clip_hook;
    assert(drm_window_clip_wanted(s,NULL) && drm_window_clip_wanted(s,&a));
    /* fx-chromefin part 9: a backend narrowing its clip to some requests (UniChrome: XvMC) */
    b.drm_window_clip_wanted=clip_wanted_xvmc;
    struct ciuki_w32_render3d_args control=a; control.kind=CIUKI_DRM_CONTROL_REF; control.resource=8;
    assert(drm_window_clip_wanted(s,NULL) && !drm_window_clip_wanted(s,&control));
    control.resource=CIUKI_DRM_IOCTL_XVMC; assert(drm_window_clip_wanted(s,&control));
    control.kind=CIUKI_DRM_CONTROL; assert(!drm_window_clip_wanted(s,&control));
    b.drm_window_clip_wanted=NULL;
    assert(!drm_window_clip(s,10,&a,&w) && clip_hook_calls==1 && clip_hook_count==1);
    w.count=0; assert(!drm_window_clip(s,10,&a,&w) && clip_hook_count==0); w.count=1;
    assert(drm_window_clip(s,11,&a,&w)==-EACCES);                                      /* another process */
    a.token=5; assert(drm_window_clip(s,10,&a,&w)==-EACCES); a.token=4;                /* another drawable */
    a.context++; assert(drm_window_clip(s,10,&a,&w)==-EACCES); a.context--;           /* another client */
    a.generation=8; assert(drm_window_clip(s,10,&a,&w)==-EACCES); a.generation=7;
    a.token=CIUKI_DRM_DESKTOP_TOKEN; assert(drm_window_clip(s,10,&a,&w)==-EACCES); a.token=4;
    assert(drm_window_clip(s,0,&a,&w)==-EACCES && drm_window_clip(s,10,&a,NULL)==-EACCES && drm_window_clip(NULL,10,&a,&w)==-EACCES);
    s->quarantined=true; assert(drm_window_clip(s,10,&a,&w)==-EACCES); s->quarantined=false;
    m.qualified=false; assert(drm_window_clip(s,10,&a,&w)==-EACCES); m.qualified=true;
    assert(clip_hook_calls==2);                                                        /* none of the refusals reached the family */
    clip_hook_result=-EINVAL; assert(drm_window_clip(s,10,&a,&w)==-EINVAL); clip_hook_result=0;   /* the family's refusal */
    struct ciuki_w32_render3d_args c=a; c.kind=CIUKI_DRM_CLOSE; c.bytes=0;
    assert(!drm_dispatch(s,10,&c,NULL,0,&fb,true) && !s->drm);
    assert(drm_window_clip(s,10,&a,&w)==-EACCES);                                      /* no client */
    /* the lease's OPEN (drm_dispatch_lease) is not a window's */
    open_saw_window=true;
    assert(!drm_dispatch_lease(s,10,&a,&info,sizeof(info),&fb) && !open_saw_window);
    assert(a.context && !drm_window_clip(s,10,&a,&w));
    c=a; c.kind=CIUKI_DRM_CLOSE; c.bytes=0; assert(!drm_dispatch(s,10,&c,NULL,0,&fb,true));
    /* the desktop's own client is never a window: no hand-over */
    struct ciuki_w32_render3d_args dk=a; dk.token=CIUKI_DRM_DESKTOP_TOKEN; dk.width=640; dk.height=480; dk.kind=CIUKI_DRM_OPEN;
    open_saw_window=true;
    assert(!drm_dispatch(s,2,&dk,&info,sizeof(info),&fb,true) && !open_saw_window && drm_client_desktop(s));
    assert(dk.context && drm_window_clip(s,2,&dk,&w)==-EACCES);
    assert(!drm_close_service(s));
    free(s);
    puts("fx-gpuhist round 19 DRM framework: window clip hand-over for the caller's own window client only, the "
         "family's refusal propagated, window_open set for a drawable's OPEN and not for the lease's or the desktop's PASS");
}

/* fx-q3scanout (owner decision 2026-12-04; drm.h "exclusive full-screen front
 * buffer"): the common admission every family reads during its client's OPEN.
 * Only the present lease's own OPEN of a client that is exactly the leased
 * mode, in its pixel format and 16-bit layout, on a scanout that is not a RAM
 * shadow, gets screen_lease; a window drawable's client, the desktop's, a
 * smaller mode, another depth and a frame the family would have to convert
 * never do. The flag is the OPEN's alone, and a family that ignores it (this
 * model: private planes, PRESENT copies) is not affected: its PRESENT still
 * reaches the driver once per request. */
static bool open_saw_screen, open_saw_flip;
static int screen_open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    open_saw_screen=s->screen_lease; open_saw_flip=s->flip_lease;
    return open_device(s,a,i,p);
}
static bool screen_open(struct render3d_service *s,const struct fb_device *fb,uint32_t width,uint32_t height,uint32_t bits,
                        uint32_t token,bool lease) {
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=token,
        .generation=7,.width=width,.height=height,.format=bits,.bytes=sizeof(info)};
    open_saw_screen=open_saw_flip=false;
    int e=lease ? drm_dispatch_lease(s,10,&a,&info,sizeof(info),fb) : drm_dispatch(s,10,&a,&info,sizeof(info),fb,true);
    assert(!e && s->drm && !s->screen_lease && !s->flip_lease);    /* the flags are the OPEN's alone */
    bool seen=open_saw_screen;
    /* PRESENT reaches the family once whatever the admission. */
    struct model *m=s->device; unsigned presents=m->presents;
    struct ciuki_w32_render3d_args p=a; p.kind=CIUKI_DRM_PRESENT; p.bytes=0; p.format=0;
    assert(!drm_dispatch(s,10,&p,NULL,0,fb,true) && m->presents==presents+1);
    struct ciuki_w32_render3d_args c=a; c.kind=CIUKI_DRM_CLOSE; c.bytes=0;
    assert(!drm_dispatch(s,10,&c,NULL,0,fb,true) && !s->drm);
    return seen;
}
/* fx-d3d89 round 4 (lead decision 3, drm.h drm_depth_matches): an OPEN of another colour depth than the
 * screen is refused by drm.c for every family, before the reserve and the driver's open, with -EOPNOTSUPP and
 * without quarantine; the same OPEN at the screen's depth then succeeds. */
static void depth_refused(struct render3d_service *s,const struct fb_device *fb,uint32_t width,uint32_t height,
                          uint32_t bits,bool lease) {
    struct model *m=s->device; unsigned opens=m->opens,queries=m->queries;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,
        .generation=7,.width=width,.height=height,.format=bits,.bytes=sizeof(info)};
    int e=lease ? drm_dispatch_lease(s,10,&a,&info,sizeof(info),fb) : drm_dispatch(s,10,&a,&info,sizeof(info),fb,true);
    assert(e==-EOPNOTSUPP && !s->drm && m->opens==opens && !s->quarantined && s->admission && !s->faulted);
    /* QUERY plans layouts for a mode not set yet (WineD3D reads its formats on the desktop): not refused */
    struct ciuki_w32_render3d_args q=a; q.kind=CIUKI_DRM_QUERY;
    assert(!drm_dispatch(s,10,&q,&info,sizeof(info),fb,true) && m->queries==queries+1);
}
static uint32_t reply_bits;
static int reply_bits_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    int e=open_device(s,a,i,p); i->color_bits=reply_bits; return e;
}
static void screen_lease_tests(void) {
    struct model m={.qualified=true};
    struct drm_driver d={.id = 1, .open = screen_open_device, .close = close_device, .control = control,
        .transfer = transfer, .present = present};
    struct render3d_backend b={.drm=&d,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    s->backend=&b; s->device=&m; s->generation=7; s->admission=true;
    s->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    struct fb_device fb={.present=true,.width=1024,.height=768,.pitch=2048,.bpp=16,.generation=7,
        .red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5};
    /* the lease's client at the leased mode: admitted (and laid out for a flip where the family flips) */
    assert(screen_open(s,&fb,1024,768,16,4,true) && open_saw_flip);
    /* a window drawable's client of the same size: never */
    assert(!screen_open(s,&fb,1024,768,16,4,false) && !open_saw_flip);
    /* the desktop's own client: never, even through the lease's dispatch */
    assert(!screen_open(s,&fb,1024,768,16,CIUKI_DRM_DESKTOP_TOKEN,true));
    assert(!screen_open(s,&fb,1024,768,16,CIUKI_DRM_DESKTOP_TOKEN,false));
    /* a client smaller than the mode (centred by PRESENT), another depth */
    assert(!screen_open(s,&fb,800,600,16,4,true));
    assert(!screen_open(s,&fb,1024,600,16,4,true));
    depth_refused(s,&fb,1024,768,32,true);
    depth_refused(s,&fb,1024,768,32,false);   /* a window drawable on the 16 bpp desktop too */
    /* a RAM shadow is not a scanout */
    struct fb_device shadow=fb; shadow.windowed=true;
    assert(!screen_open(s,&shadow,1024,768,16,4,true));
    /* a 16-bit desktop of the other layout: the family converts every frame, so its front is not the screen */
    struct fb_device x555=fb; x555.red_pos=10; x555.green_size=5;
    assert(drm_frame_conversion(&x555,false)!=DRM_CONVERT_NONE && !screen_open(s,&x555,1024,768,16,4,true));
    b.drm_window_x1r5g5b5=true;                                   /* a family whose 16-bit frames are x1r5g5b5 */
    assert(screen_open(s,&x555,1024,768,16,4,true) && !screen_open(s,&fb,1024,768,16,4,true));
    b.drm_window_x1r5g5b5=false;
    /* 32 bpp */
    struct fb_device fb32={.present=true,.width=640,.height=480,.pitch=2560,.bpp=32,.generation=7,
        .red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8};
    assert(screen_open(s,&fb32,640,480,32,4,true));
    depth_refused(s,&fb32,640,480,16,true);
    depth_refused(s,&fb32,640,480,16,false);
    /* a 15 bpp (X1R5G5B5) screen is a 16-bit one: a 16-bit drawable opens, a 32-bit one is refused */
    struct fb_device fb15=x555; fb15.bpp=15;
    assert(!screen_open(s,&fb15,1024,768,16,4,false));
    depth_refused(s,&fb15,1024,768,32,false);
    assert(drm_depth_matches(&fb15,16) && !drm_depth_matches(&fb15,15) && drm_depth_matches(&fb32,32) &&
        !drm_depth_matches(&fb32,24) && !drm_depth_matches(NULL,16));
    /* the pure admission */
    assert(drm_screen_lease(&fb,true,false,1024,768,16,false) && !drm_screen_lease(NULL,true,false,1024,768,16,false) &&
        !drm_screen_lease(&fb,false,false,1024,768,16,false) && !drm_screen_lease(&fb,true,true,1024,768,16,false) &&
        !drm_screen_lease(&fb,true,false,0,0,16,false));
    /* fx-d3d89 round 4: an OPEN without a format takes the family's own layout, which must be at the screen's
     * depth: a reply of another depth is closed and refused (-EOPNOTSUPP, no quarantine), one at the depth opens. */
    d.open=reply_bits_open;
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,
        .generation=7,.width=640,.height=480,.bytes=sizeof(info)};
    unsigned closes=m.closes;
    reply_bits=16;
    assert(drm_dispatch_lease(s,10,&a,&info,sizeof(info),&fb32)==-EOPNOTSUPP && !s->drm && m.closes==closes+1 &&
        !s->quarantined && s->admission);
    reply_bits=32;
    assert(!drm_dispatch_lease(s,10,&a,&info,sizeof(info),&fb32) && s->drm && info.color_bits==32);
    struct ciuki_w32_render3d_args c=a; c.kind=CIUKI_DRM_CLOSE; c.bytes=0;
    assert(!drm_dispatch(s,10,&c,NULL,0,&fb32,true) && !s->drm);
    d.open=screen_open_device;
    free(s);
    puts("fx-q3scanout DRM framework: screen_lease for the present lease's client at the leased mode, format and layout only "
         "(never a window drawable, the desktop, a smaller mode, a RAM shadow or a converted frame), set for the OPEN alone, "
         "PRESENT still one driver call PASS");
    puts("fx-d3d89 round 4 DRM framework: an OPEN of another colour depth than the screen (lease or window; 15 bpp is "
         "16-bit) refused -EOPNOTSUPP before the driver, without quarantine, QUERY still answered; a format-less OPEN "
         "whose layout is of another depth closed and refused PASS");
}

int main(void) {
    screen_lease_tests();
    window_clip_tests();
    ages_tests();
    wait_vblank_tests();
    struct model m={.qualified=true};
    struct drm_driver driver={.id = 1, .open = open_device, .close = close_device, .control = control,
        .transfer = transfer, .present = present};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified,.reserve=reserve,.unreserve=unreserve};
    struct render3d_service *s=calloc(1,sizeof(*s)); assert(s);
    s->backend=&backend; s->device=&m; s->generation=7; s->admission=true;
    s->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    struct fb_device fb={.width=640,.height=480,.generation=7}; struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,
        .generation=7,.width=640,.height=480,.bytes=sizeof(info)};
    struct ciuki_w32_render3d_args q={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,
        .width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(s,11,&q,&info,sizeof(info),&fb,false));
    assert(info.driver==1 && m.queries==1 && !m.opens && !m.reserves && !m.closes && !s->drm && !s->next_handle);
    q.context=1;assert(drm_dispatch(s,11,&q,&info,sizeof(info),&fb,false)==-22);q.context=0;
    q.bytes--;assert(drm_dispatch(s,11,&q,&info,sizeof(info),&fb,false)==-22);q.bytes++;
    q.width=641;assert(drm_dispatch(s,11,&q,&info,sizeof(info),&fb,false)==-22);q.width=640;
    s->quarantined=true;assert(drm_dispatch(s,11,&q,&info,sizeof(info),&fb,false)==-13);s->quarantined=false;
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,false)==-13 && !m.opens);
    m.qualified=false; assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-13); m.qualified=true;
    s->contexts[0].live=s->contexts[0].hardware=true;
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-16); s->contexts[0].live=false;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && a.context==1 && info.driver==1);
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-16 && m.opens==1);
    assert(!drm_dispatch(s,11,&q,&info,sizeof(info),&fb,false) && s->drm && m.opens==1 && m.reserves==1);
    a.kind=CIUKI_DRM_CONTROL; a.bytes=0;
    assert(drm_dispatch(s,11,&a,NULL,0,&fb,true)==-13);
    a.token=5; assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-13); a.token=4;
    a.context=2; assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-13); a.context=1;
    a.generation=8; assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-13); a.generation=7;
    assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && a.sequence_lo==42 && m.controls==1);
    a.kind=CIUKI_DRM_PRESENT; assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && m.presents==1);
    a.kind=CIUKI_DRM_PRESENT_PLANE;a.resource=CIUKI_DRM_BACK;
    assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-EOPNOTSUPP && m.presents==1);
    a.resource=CIUKI_DRM_DEPTH;
    assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-EINVAL && m.presents==1);
    driver.present_plane=present_plane;a.resource=CIUKI_DRM_BACK;
    assert(drm_dispatch(s,10,&a,NULL,0,&fb,false)==-EACCES && m.presents==1);
    assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && m.plane==CIUKI_DRM_BACK && m.presents==2);
    a.resource=CIUKI_DRM_FRONT;
    assert(!drm_dispatch(s,10,&a,NULL,0,&fb,true) && m.plane==CIUKI_DRM_FRONT && m.presents==3);
    a.resource=0;
    m.stuck=true; a.kind=CIUKI_DRM_CLOSE;
    assert(drm_dispatch(s,10,&a,NULL,0,&fb,true)==-5 && s->drm && !m.unreserves);
    m.stuck=false; drm_reap(s,gone); assert(!s->drm && m.closes==1 && m.unreserves==1);
    a.kind=CIUKI_DRM_OPEN; a.bytes=sizeof(info);
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && a.context==2);
    m.stuck=true; drm_reap(s,gone); assert(s->drm && s->quarantined && !s->admission && s->close_refused && !s->faulted);
    m.stuck=false; assert(!drm_close_service(s));
    s->admission=true;s->quarantined=s->close_refused=false;s->next_handle=UINT32_MAX;
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-28 && !s->drm && m.opens==2);
    puts("DRM framework: lease/pid/token/generation/handle/exclusive heap/revocation/retention PASS");
    /* fx-anim3d: the desktop's animation client yields the device. */
    s->next_handle=10;
    struct ciuki_w32_render3d_args d={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=CIUKI_DRM_DESKTOP_TOKEN,
        .generation=7,.width=640,.height=480,.bytes=sizeof(info)};
    unsigned opens=m.opens,closes=m.closes,unreserves=m.unreserves;
    struct drm_desktop_yields y0,y1; drm_desktop_yields(&y0);
    /* The desktop's QUERY: EBUSY beside any client or hardware context. */
    struct ciuki_w32_render3d_args dq={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,.token=CIUKI_DRM_DESKTOP_TOKEN,
        .width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(s,2,&dq,&info,sizeof(info),&fb,false));
    s->contexts[1].live=s->contexts[1].hardware=true;
    assert(drm_dispatch(s,2,&dq,&info,sizeof(info),&fb,false)==-EBUSY); s->contexts[1].live=false;
    assert(!drm_dispatch(s,2,&d,&info,sizeof(info),&fb,true) && s->drm && drm_client_desktop(s) && drm_client_pid(s)==2);
    assert(m.opens==opens+1 && !drm_yield_desktop(NULL,"none"));
    /* The desktop's second OPEN is refused as any client's. */
    assert(drm_dispatch(s,2,&d,&info,sizeof(info),&fb,true)==-EBUSY && m.closes==closes);
    /* A game's lease OPEN closes the desktop's client first and gets the device. */
    a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,.generation=7,
        .width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm && !drm_client_desktop(s) && drm_client_pid(s)==10);
    assert(m.closes==closes+1 && m.unreserves==unreserves+1 && m.opens==opens+2);
    drm_desktop_yields(&y1); assert(y1.count==y0.count+1 && y1.pid==2 && !y1.error && !strcmp(y1.why,"open"));
    /* The desktop's request on its closed client is refused (no client of its own). */
    d.kind=CIUKI_DRM_CONTROL; d.bytes=0; d.context=11;
    assert(drm_dispatch(s,2,&d,NULL,0,&fb,true)==-EACCES && m.controls==1);
    /* Beside the game's client the desktop's QUERY and OPEN are refused: the game is never displaced. */
    assert(drm_dispatch(s,2,&dq,&info,sizeof(info),&fb,false)==-EBUSY);
    d.kind=CIUKI_DRM_OPEN; d.bytes=sizeof(info);
    assert(drm_dispatch(s,2,&d,&info,sizeof(info),&fb,true)==-EBUSY && drm_client_pid(s)==10);
    assert(!drm_close_service(s));
    /* A desktop client whose close is refused (engine not proven idle) keeps
     * the device: the other OPEN gets EBUSY, nothing is lost. */
    assert(!drm_dispatch(s,2,&d,&info,sizeof(info),&fb,true) && drm_client_desktop(s));
    m.stuck=true;
    assert(drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true)==-EBUSY && drm_client_desktop(s));
    drm_desktop_yields(&y1); assert(y1.error==-5);
    m.stuck=false; assert(!drm_yield_desktop(s,"context") && !s->drm);
    drm_desktop_yields(&y1); assert(!strcmp(y1.why,"context") && !y1.error);
    puts("fx-anim3d DRM framework: desktop client flag, yield on another OPEN and on a context, refused close keeps it, desktop never displaces a client PASS");
    /* fx-q3exit (trial upd12o): a second closer while the driver's close
     * blocks never re-enters it, never quarantines, and no request reaches
     * the half-closed client; the first close completes and frees it. */
    a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,.generation=7,
        .width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    closing_service=s; closing_fb=&fb; closing_open=a;
    closing_control=a; closing_control.kind=CIUKI_DRM_CONTROL; closing_control.bytes=0; closing_control.context=a.context;
    closing_query=q;
    closes=m.closes; unreserves=m.unreserves; unsigned controls=m.controls,queries=m.queries;
    during_close=second_closer;
    assert(!drm_close_service(s) && !s->drm && !s->drm_exclusive);
    assert(closing_results[0]==-EBUSY && !closing_results[1] && closing_results[2]==-EACCES &&
        closing_results[3]==-EBUSY && closing_results[4]==-EBUSY && closing_results[5]==-EBUSY);
    assert(m.closes==closes+1 && m.unreserves==unreserves+1 && m.controls==controls && m.queries==queries &&
        !s->quarantined && s->admission);
    /* A transiently refused close (EBUSY, EAGAIN, EINTR) is retried by the
     * next reap; only a close that fails its idle proof quarantines. */
    a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    static const int transient[]={-EBUSY,-EAGAIN,-EINTR};
    for (unsigned i=0;i<3;i++) {
        m.busy=transient[i]; drm_reap(s,gone);
        assert(s->drm && !s->quarantined && s->admission && !s->drm_exclusive);
    }
    m.busy=0; drm_reap(s,gone); assert(!s->drm && !s->quarantined && s->admission);
    /* A reap while another thread closes does nothing at all. */
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    s->drm_exclusive=true; closes=m.closes;
    drm_reap(s,gone); assert(s->drm && m.closes==closes && !s->quarantined);
    assert(drm_close_service(s)==-EBUSY && s->drm && m.closes==closes);
    s->drm_exclusive=false; assert(!drm_close_service(s) && !s->drm);
    /* The reap's poll of a live client is a user of the client: a close from
     * another thread meanwhile is refused and never frees it under the poll. */
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    driver.poll=poll_device; closes=m.closes;
    drm_reap(s,live);
    assert(poll_close_result==-EBUSY && s->drm && !s->drm_exclusive && !s->quarantined && m.closes==closes);
    driver.poll=NULL; assert(!drm_close_service(s) && !s->drm && m.closes==closes+1);
    /* A client request is a user while it runs: a close from another
     * thread meanwhile is refused and the client survives the request. */
    a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    struct ciuki_w32_render3d_args ctl=a; ctl.kind=CIUKI_DRM_CONTROL; ctl.bytes=0;
    controls=m.controls; closes=m.closes; control_service=s;
    assert(!drm_dispatch(s,10,&ctl,NULL,0,&fb,true) && m.controls==controls+1 && ctl.sequence_lo==42);
    assert(during_control_result==-EBUSY && s->drm && !s->drm_exclusive && m.closes==closes);
    assert(!drm_close_service(s) && !s->drm && m.closes==closes+1);
    /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): why the
     * reap quarantined. A close the driver refused (its idle proof failed)
     * is not a fault: close_refused alone, the client kept for the stop's
     * close. A failed poll is a fault. Neither a transient refusal nor a
     * clean close records anything. */
    assert(!s->close_refused && !s->faulted);
    a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    m.stuck=true; drm_reap(s,gone);
    assert(s->quarantined && s->close_refused && !s->faulted && !s->admission && s->drm && !s->drm_exclusive);
    m.stuck=false; assert(!drm_close_service(s) && !s->drm);   /* the stop's close ends the client */
    assert(s->quarantined && s->close_refused && !s->faulted);
    s->quarantined=s->close_refused=false; s->admission=true;   /* a new service of the next mode */
    a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    driver.poll=failed_poll; drm_reap(s,live); driver.poll=NULL;
    assert(s->quarantined && s->faulted && !s->close_refused && !s->admission && s->drm);
    assert(!drm_close_service(s) && !s->drm);
    puts("fx-q3exit round 2 DRM framework: a refused close quarantines as close_refused (no fault), a failed poll as a fault PASS");
    /* fx-q3exit round 3 (review finding 1): the reap's lease callback closes
     * the client (another thread's accelerator stop while the validation
     * sleeps) and answers live. The reap holds a user reference from before
     * it reads the client: that close is refused EBUSY and the poll that
     * follows uses a live client. Before, the close freed it and the poll
     * read the freed client (ASan: heap-use-after-free in drm_reap). */
    s->quarantined=s->faulted=false; s->admission=true; a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    driver.poll=counted_poll; lease_service=s; lease_calls=polls=0; closes=m.closes; unreserves=m.unreserves;
    drm_reap(s,lease_close_then_live);
    assert(lease_calls==1 && lease_close_result==-EBUSY && polls==1 && s->drm && m.closes==closes);
    assert(!s->quarantined && s->admission && !s->drm_exclusive && !s->drm_users);
    /* The same, answering dead: the refused close leaves the client to the
     * reap, which drops its reference first and closes the same client
     * (handle re-checked) under the exclusion, once. */
    lease_close_result=1;
    drm_reap(s,lease_close_then_dead);
    assert(lease_calls==2 && lease_close_result==-EBUSY && polls==1 && !s->drm && m.closes==closes+1 &&
        m.unreserves==unreserves+1 && !s->quarantined && s->admission && !s->drm_exclusive && !s->drm_users);
    driver.poll=NULL;
    free(s);
    puts("fx-q3exit round 3 DRM framework: the reap holds a user reference through the lease validation and the poll (a close in the lease callback refused EBUSY, no freed client polled), a dead lease closes the same client after the reference is dropped PASS");
    /* fx-q3exit round 3 (review finding 2): the OPEN transaction and the
     * service teardown share the exclusion. */
    struct owner o={0};
    const struct render3d_backend owned={.drm=&(struct drm_driver){
        .id=1,.open=owner_open,.close=owner_close,.control=control,
        .transfer=transfer,.present=present},
        .qualified=owner_qualified,.reserve=owner_reserve,.unreserve=owner_unreserve,.detach=owner_detach};
    struct render3d_service *t=calloc(1,sizeof(*t)); assert(t);
    t->backend=&owned; t->device=&o; t->generation=7; t->admission=true;
    t->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    owner_service=t; nested_fb=&fb;
    struct ciuki_w32_render3d_args g={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,.generation=7,
        .width=640,.height=480,.bytes=sizeof(info)};
    /* (1) The mode set's teardown while the OPEN's driver open blocks with
     * s->drm still null. Before, render3d_close skipped the DRM step on the
     * null client, closed the admission and detached (the heap freed), and
     * the open resumed on the retired heap (ASan: heap-use-after-free in
     * owner_open) and published its client into the closed service. Now the
     * teardown is refused EBUSY (transient: the mode set's retry), the OPEN
     * completes, and the retried teardown closes the client and the service. */
    during_open=teardown; teardown_result=1;
    assert(!drm_dispatch(t,10,&g,&info,sizeof(info),&fb,true) && t->drm && g.context==1);
    assert(teardown_result==-EBUSY && t->admission && o.opens==1 && o.reserves==1 && !o.detaches && o.heap);
    assert(!t->drm_exclusive && !t->drm_users);
    assert(!render3d_close(t) && !t->drm && !t->admission && o.closes==1 && o.unreserves==1 && o.detaches==1 && !o.heap);
    /* After the teardown an OPEN is refused (admission closed): no client
     * enters a closed service, nothing is reserved. */
    g.context=0;
    assert(drm_dispatch(t,10,&g,&info,sizeof(info),&fb,true)==-EACCES && !t->drm && o.reserves==1);
    /* (2) The same teardown during the OPEN's reserve. */
    t->admission=true; during_reserve=teardown; teardown_result=1;
    assert(!drm_dispatch(t,10,&g,&info,sizeof(info),&fb,true) && t->drm && teardown_result==-EBUSY && o.opens==2);
    assert(!render3d_close(t) && !t->drm && o.closes==2 && o.unreserves==2 && o.detaches==2);
    /* (3) A teardown holding the exclusion with no client open (inside its
     * detach, the admission already closed under it): an OPEN is refused
     * before any reserve or open, the desktop yield has nothing to close,
     * the readers see no client and the reap does nothing. */
    t->admission=true; nested_open=g; during_detach=open_during_teardown; lease_calls=0;
    unsigned reserves=o.reserves;
    int closed=render3d_close(t);
    if(closed || nested_open_result!=-EACCES || nested_yield_result || nested_owned || nested_desktop)
        fprintf(stderr,"teardown=%d open=%d yield=%d owned=%d desktop=%d\n",closed,nested_open_result,nested_yield_result,nested_owned,nested_desktop);
    assert(!closed && nested_open_result==-EACCES && !nested_yield_result && !nested_owned && !nested_desktop);
    assert(!lease_calls && o.reserves==reserves && !t->drm && !t->drm_exclusive && o.detaches==3);
    /* The exclusion itself, held with the admission still open (a teardown
     * that has not reached its admission yet, or an OPEN in flight): an
     * OPEN, a CLOSE and a second teardown are refused EBUSY, nothing is
     * reserved, opened or detached. */
    t->admission=true; assert(render3d_drm_exclude(t));
    assert(drm_dispatch(t,10,&g,&info,sizeof(info),&fb,true)==-EBUSY && render3d_close(t)==-EBUSY);
    struct ciuki_w32_render3d_args gx=g; gx.kind=CIUKI_DRM_CLOSE; gx.bytes=0; gx.context=1;
    assert(drm_dispatch(t,10,&gx,NULL,0,&fb,true)==-EBUSY && render3d_close_requalified(t)==-EBUSY);
    assert(o.reserves==reserves && o.opens==2 && o.detaches==3 && t->admission && !t->drm);
    render3d_drm_unexclude(t);
    /* (4) The device is lost while the OPEN's driver open blocks (another
     * thread's stop marks the service lost: VMware's 2D fault path): the
     * admission is re-checked before the publication and the client is
     * rolled back (driver close, unreserve, free). */
    t->admission=true; during_open=lose_device; g.context=0;
    assert(drm_dispatch(t,10,&g,&info,sizeof(info),&fb,true)==-EACCES && !t->drm && !g.context);
    assert(o.opens==3 && o.closes==3 && o.unreserves==3 && t->quarantined && t->faulted);
    /* (5) The same with a rollback close the driver refuses: the client stays
     * published for the existing close paths (a failed close retains it),
     * every request refused; the stop's teardown closes it later and the
     * quarantined service is retained (-EIO). */
    t->quarantined=t->faulted=false; t->admission=true; during_open=lose_device_stuck;
    assert(drm_dispatch(t,10,&g,&info,sizeof(info),&fb,true)==-EACCES && t->drm && !g.context && o.closes==3);
    struct ciuki_w32_render3d_args gc=g; gc.kind=CIUKI_DRM_CONTROL; gc.bytes=0; gc.context=t->next_handle;
    assert(drm_dispatch(t,10,&gc,NULL,0,&fb,true)==-EACCES);
    assert(render3d_close(t)==-EIO && t->drm && o.closes==3);
    o.stuck=false;
    assert(render3d_close(t)==-EIO && !t->drm && o.closes==4 && o.unreserves==4 && t->quarantined && !t->drm_exclusive);
    free(o.heap); free(t);
    puts("fx-q3exit round 3 DRM framework: an OPEN holds the exclusion from its reserve to its publication or rollback (a teardown during its reserve or driver open refused EBUSY, no open on a retired heap, no client in a closed service), a teardown holds it with no client open, a lost admission rolls the client back PASS");
    puts("fx-q3exit DRM framework: one closer at a time (a second close EBUSY without re-entry, reap skips, client requests EACCES, OPEN/QUERY/CLOSE EBUSY), transient close refusals retried by the reap, never quarantined, a close never beside the reap's poll or a client request (users counted) PASS");
    /* fx-revokebusy (trial upd12t boot 81): the reap's close held the
     * exclusion through its attempt END writes while the lease revoke's
     * accelerator stop ran; its render3d_close was refused EBUSY. Every
     * client transaction that holds the exclusion is now counted while it
     * holds it (fbdev's mode change waits for the count), the service
     * teardown is not, and a reap leaves its client to a mode change's stop. */
    uint32_t started0,started;
    assert(!drm_transactions(&started0));
    struct owner o2={0};
    struct render3d_service *v=calloc(1,sizeof(*v)); assert(v);
    v->backend=&owned; v->device=&o2; v->generation=7; v->admission=true;
    v->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    owner_service=v;
    g=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,.generation=7,
        .width=640,.height=480,.bytes=sizeof(info)};
    /* (1) An OPEN is counted from before its reserve to its publication. */
    during_reserve=observe; seen_live=99;
    assert(!drm_dispatch(v,10,&g,&info,sizeof(info),&fb,true) && v->drm);
    assert(seen_live==1 && seen_started==started0+1 && !drm_transactions(&started) && started==started0+1);
    during_open=observe; seen_live=99;
    struct ciuki_w32_render3d_args g2=g; g2.context=0;
    assert(drm_dispatch(v,10,&g2,&info,sizeof(info),&fb,true)==-EBUSY && seen_live==99);   /* a second OPEN: refused before the open */
    during_open=0;
    assert(!drm_transactions(&started) && started==started0+2);
    /* (2) The service teardown (the accelerator stop's render3d_close) is
     * not a client transaction: the mode change that runs it never waits
     * for itself. */
    during_detach=observe; seen_live=99;
    assert(!render3d_close(v) && !v->drm && o2.closes==1 && o2.detaches==1);
    assert(!seen_live && seen_started==started0+2 && !drm_transactions(&started) && started==started0+2);
    free(o2.heap); free(v);
    struct render3d_service *u=calloc(1,sizeof(*u)); assert(u);
    u->backend=&backend; u->device=&m; u->generation=7; u->admission=true;
    u->host=(struct render3d_host){.alloc=allocate,.free=deallocate};
    a=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=4,.generation=7,
        .width=640,.height=480,.bytes=sizeof(info)};
    /* (3) The client's CLOSE, counted while the driver closes. */
    assert(!drm_dispatch(u,10,&a,&info,sizeof(info),&fb,true) && u->drm);
    struct ciuki_w32_render3d_args uc=a; uc.kind=CIUKI_DRM_CLOSE; uc.bytes=0;
    uc.context=a.context;
    assert(drm_dispatch(u,11,&uc,NULL,0,&fb,true)==-EACCES && u->drm);   /* another process: refused, still balanced */
    assert(!drm_transactions(&started) && started==started0+4);
    during_close=observe; seen_live=99; closes=m.closes;
    assert(!drm_dispatch(u,10,&uc,NULL,0,&fb,true) && !u->drm && m.closes==closes+1);
    assert(seen_live==1 && seen_started==started0+5 && !drm_transactions(NULL));
    /* (4) The reap's close of a dead lease, and drm_close_service. */
    a.context=0; assert(!drm_dispatch(u,10,&a,&info,sizeof(info),&fb,true) && u->drm);
    uc.context=a.context; /* this file, not the earlier closed handle */
    during_close=observe; seen_live=99;
    u->recovery_pending=true;
    assert(drm_dispatch(u,10,&uc,NULL,0,&fb,true)==-EAGAIN); /* pending before attempt */
    u->recovery_attempting=true;
    assert(drm_dispatch(u,10,&uc,NULL,0,&fb,true)==-EAGAIN);
    drm_reap(u,gone);assert(u->drm); /* an executing attempt owns exclusion */
    u->recovery_attempting=false;u->recovery_failed=true;
    assert(drm_wait_vblank(u,10,&uc,&(struct ciuki_drm_wait_vblank){0},NULL,NULL)==-EIO);
    u->admission=false;u->quarantined=true;m.qualified=false;
    assert(drm_dispatch(u,11,&uc,NULL,0,NULL,false)==-EACCES && u->drm);
    assert(!drm_dispatch(u,10,&uc,NULL,0,NULL,false) && !u->drm && seen_live==1 && !drm_transactions(NULL));
    u->admission=true;u->quarantined=false;m.qualified=true;
    u->recovery_pending=u->recovery_failed=false;
    a.context=0; assert(!drm_dispatch(u,10,&a,&info,sizeof(info),&fb,true) && u->drm);
    during_close=observe; seen_live=99;
    assert(!drm_close_service(u) && !u->drm && seen_live==1 && !drm_transactions(NULL));
    /* (5) The desktop yield (a hardware context starts). */
    d=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=CIUKI_DRM_DESKTOP_TOKEN,
        .generation=7,.width=640,.height=480,.bytes=sizeof(info)};
    assert(!drm_dispatch(u,2,&d,&info,sizeof(info),&fb,true) && drm_client_desktop(u));
    during_close=observe; seen_live=99;
    assert(!drm_yield_desktop(u,"context") && !u->drm && seen_live==1 && !drm_transactions(NULL));
    /* (6) A mode change waiting or admitting: the reap of a dead lease
     * leaves the client to the change's stop (nothing closed, nothing
     * quarantined, the count balanced); a live lease's poll still runs. */
    a.context=0; assert(!drm_dispatch(u,10,&a,&info,sizeof(info),&fb,true) && u->drm);
    change_model=true; closes=m.closes; drm_transactions(&started);
    drm_reap(u,gone);
    assert(u->drm && m.closes==closes && !u->quarantined && u->admission && !u->drm_exclusive && !u->drm_users);
    uint32_t after; assert(!drm_transactions(&after) && after==started+1);
    driver.poll=counted_poll; polls=0;
    drm_reap(u,live); assert(polls==1 && u->drm && m.closes==closes);
    driver.poll=NULL;
    /* fx-q3submit: the submit worker's drain. A family without the hook is
     * never called and nothing of it changes (every family but the PIO-fed
     * ones); with it the answer is "words still wait" or not; a holder of
     * the lifetime exclusion (a close, an OPEN, a teardown) is left alone;
     * a fault the driver saw quarantines the service as a failed poll. */
    assert(!drm_drains(u) && !drm_drain(u) && !drm_drain(NULL) && !u->quarantined && u->admission);
    driver.drain=counted_drain; drains=0; drain_answer=1;
    assert(drm_drains(u) && drm_drain(u)==1 && drains==1 && !u->drm_users);
    drain_answer=0; assert(!drm_drain(u) && drains==2 && !u->quarantined && u->admission);
    u->drm_exclusive=true; drain_answer=1; assert(!drm_drain(u) && drains==2 && !u->drm_users); u->drm_exclusive=false;
    drain_answer=-EIO; assert(!drm_drain(u) && drains==3 && u->quarantined && !u->admission && u->faulted);
    drain_answer=1; assert(!drm_drain(u) && drains==3);   /* a quarantined service is not drained */
    u->quarantined=false; u->admission=true; u->faulted=false; driver.drain=NULL;
    assert(!drm_drains(u));
    /* The change's stop closes the client itself (render3d_close), once;
     * the reap after it finds nothing. */
    assert(!render3d_close(u) && !u->drm && !u->admission && m.closes==closes+1);
    drm_reap(u,gone); assert(m.closes==closes+1);
    change_model=false;
    /* (7) A change published after the reap counted its close (read the
     * flag already): the close goes on, and the change sees it counted. */
    u->admission=true; a.context=0;
    assert(!drm_dispatch(u,10,&a,&info,sizeof(info),&fb,true) && u->drm);
    during_close=observe_then_change; seen_live=99; closes=m.closes;
    drm_reap(u,gone);
    assert(!u->drm && m.closes==closes+1 && seen_live==1 && change_model && !drm_transactions(NULL));
    change_model=false;
    free(u);
    assert(!drm_transactions(&started) && started>started0);
    puts("fx-revokebusy DRM framework: OPEN, CLOSE (also refused), the reap's close, drm_close_service and the desktop yield counted while they hold the exclusion (balanced on every path), the service teardown not counted, a reap during a mode change leaves its client to the stop's close, a change published after the reap's count sees the close PASS");
}
