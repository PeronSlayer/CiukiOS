/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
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
int main(void) {
    struct model m={.qualified=true};
    struct drm_driver driver={1,open_device,close_device,control,transfer,present,NULL,NULL,NULL /* fx-glwindow present_window */,NULL /* fx-q3cpu control_ref */,NULL /* fx-q3cpu round 5 control_out */};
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
    assert(!drm_close_service(s) && !s->drm && !s->drm_closing);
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
        assert(s->drm && !s->quarantined && s->admission && !s->drm_closing);
    }
    m.busy=0; drm_reap(s,gone); assert(!s->drm && !s->quarantined && s->admission);
    /* A reap while another thread closes does nothing at all. */
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    s->drm_closing=true; closes=m.closes;
    drm_reap(s,gone); assert(s->drm && m.closes==closes && !s->quarantined);
    assert(drm_close_service(s)==-EBUSY && s->drm && m.closes==closes);
    s->drm_closing=false; assert(!drm_close_service(s) && !s->drm);
    /* The reap's poll of a live client is a user of the client: a close from
     * another thread meanwhile is refused and never frees it under the poll. */
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    driver.poll=poll_device; closes=m.closes;
    drm_reap(s,live);
    assert(poll_close_result==-EBUSY && s->drm && !s->drm_closing && !s->quarantined && m.closes==closes);
    driver.poll=NULL; assert(!drm_close_service(s) && !s->drm && m.closes==closes+1);
    /* A client request is a user while it runs: a close from another
     * thread meanwhile is refused and the client survives the request. */
    a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    struct ciuki_w32_render3d_args ctl=a; ctl.kind=CIUKI_DRM_CONTROL; ctl.bytes=0;
    controls=m.controls; closes=m.closes; control_service=s;
    assert(!drm_dispatch(s,10,&ctl,NULL,0,&fb,true) && m.controls==controls+1 && ctl.sequence_lo==42);
    assert(during_control_result==-EBUSY && s->drm && !s->drm_closing && m.closes==closes);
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
    assert(s->quarantined && s->close_refused && !s->faulted && !s->admission && s->drm && !s->drm_closing);
    m.stuck=false; assert(!drm_close_service(s) && !s->drm);   /* the stop's close ends the client */
    assert(s->quarantined && s->close_refused && !s->faulted);
    s->quarantined=s->close_refused=false; s->admission=true;   /* a new service of the next mode */
    a.context=0;
    assert(!drm_dispatch(s,10,&a,&info,sizeof(info),&fb,true) && s->drm);
    driver.poll=failed_poll; drm_reap(s,live); driver.poll=NULL;
    assert(s->quarantined && s->faulted && !s->close_refused && !s->admission && s->drm);
    assert(!drm_close_service(s) && !s->drm);
    free(s);
    puts("fx-q3exit round 2 DRM framework: a refused close quarantines as close_refused (no fault), a failed poll as a fault PASS");
    puts("fx-q3exit DRM framework: one closer at a time (a second close EBUSY without re-entry, reap skips, client requests EACCES, OPEN/QUERY/CLOSE EBUSY), transient close refusals retried by the reap, never quarantined, a close never beside the reap's poll or a client request (users counted) PASS");
}
