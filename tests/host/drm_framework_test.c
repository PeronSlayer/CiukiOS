/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
struct model { unsigned queries,opens,closes,reserves,unreserves,controls,transfers,presents,plane; bool qualified,stuck; };
static void *allocate(void *x,size_t n) { (void)x; return calloc(1,n); }
static void deallocate(void *x,void *p) { (void)x; free(p); }
static bool qualified(void *x,uint32_t g) { return ((struct model *)x)->qualified && g==7; }
static int reserve(void *x) { ((struct model *)x)->reserves++; return 0; }
static void unreserve(void *x) { ((struct model *)x)->unreserves++; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    struct model *m=s->device; if(a->kind==CIUKI_DRM_QUERY) { m->queries++;*p=NULL; } else { m->opens++; *p=m; }
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.generation=7,.width=a->width,.height=a->height}; return 0;
}
static int close_device(void *p) { struct model *m=p; if(m->stuck) return -5; m->closes++; return 0; }
static int control(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    (void)data; (void)bytes; ((struct model *)p)->controls++; a->sequence_lo=42; return 0;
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
    m.stuck=true; drm_reap(s,gone); assert(s->drm && s->quarantined && !s->admission);
    m.stuck=false; assert(!drm_close_service(s));
    s->admission=true;s->quarantined=false;s->next_handle=UINT32_MAX;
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
    free(s);
    puts("fx-anim3d DRM framework: desktop client flag, yield on another OPEN and on a context, refused close keeps it, desktop never displaces a client PASS");
}
