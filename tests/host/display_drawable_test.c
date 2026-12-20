/* fx-glwindow: the kernel's GPU window regions (core/display_drawable.c)
 * against a recording render3d_scanout_window: desktop authority, record
 * validation, stamps, the swap's boxes and placement, refusal while the
 * display is not the desktop's, exposure repaint, process exit.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/present_abi.h>
#include "../../src/kernel/drivers/video/render3d.h"

static struct process desktop={.pid=2,.state=PROC_LIVE}, client={.pid=5,.state=PROC_LIVE}, other={.pid=6,.state=PROC_LIVE};
static struct fb_device device={.present=true,.width=640,.height=480,.pitch=2560,.bpp=32,.generation=9};
static bool presentable_grant=true, lease_active, locked;
static unsigned wakes, scanouts, logs;
static int scanout_result;
static struct render3d_window last_window;
static struct ciuki_w32_render3d_args last_args;
static uint32_t last_pid;
static int prepare_result;
static bool prepare_changes_generation;
static unsigned prepares;
static char last_log[256];
static struct ciuki_present_drawable user_record;
static struct ciuki_drm_info user_memory_stub[1];

const struct fb_device *fbdev_get(void) { return &device; }
/* fx-drmrender render-node authority (display_render_drm_live, security_device.h): desktop and client are
 * processes of an interactive session, other has no session credential, service is a system process. */
static struct process service_process={.pid=7,.state=PROC_LIVE};
static const struct ciuki_credential session_credential={.session_id=1,.flags=CIUKI_CRED_INTERACTIVE};
struct process *proc_find(uint32_t pid)
{
    return pid==desktop.pid ? &desktop : pid==client.pid ? &client : pid==other.pid ? &other :
        pid==service_process.pid ? &service_process : NULL;
}
const struct ciuki_credential *security_credential(const struct process *p)
{ return p==&desktop || p==&client ? &session_credential : NULL; }
bool security_process_live(const struct process *p) { return p && p->state==PROC_LIVE; }
bool security_system(const struct process *p) { return p==&service_process; }
uint32_t supervisor_desktop_pid(void) { return desktop.pid; }
bool grants_display_presentable(const struct process *p) { return p==&desktop && presentable_grant; }
bool display_present_active(void) { return lease_active; }
void display_worker_wake(void) { wakes++; }
void kmutex_lock(struct kmutex *m) { (void)m; assert(!locked); locked=true; }
void kmutex_unlock(struct kmutex *m) { (void)m; assert(locked); locked=false; }
void klog(const char *fmt,...)
{
    assert(!locked); /* records are never written under the drawable lock */
    va_list ap; va_start(ap,fmt); vsnprintf(last_log,sizeof(last_log),fmt,ap); va_end(ap); logs++;
}
int copy_from_user(void *dst,uint32_t base,uint32_t n)
{
    if (base!=0x1000 || n!=sizeof(user_record)) return -EFAULT;
    memcpy(dst,&user_record,n); return 0;
}
int render3d_scanout_window(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,
                            const struct fb_device *fb,const struct render3d_window *w,unsigned *copied)
{
    assert(locked); /* the boxes cannot change under a swap */
    assert(s==(void *)0x5000 && fb->generation==device.generation);
    scanouts++; last_window=*w; last_args=*a; last_pid=pid;
    if (copied) *copied=scanout_result ? 0 : w->count;
    return scanout_result;
}
static unsigned drm_presents, dispatches;
static int drm_queue_async;   /* fx-anim3d round 3: the fake driver leaves asynchronous copies queued */
static struct render3d_window drm_window;
static struct ciuki_w32_render3d_args drm_args;
int drm_present_window(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                       const struct fb_device *fb,const struct render3d_window *w)
{
    assert(locked && s==(void *)0x5000 && (pid==client.pid || pid==desktop.pid) && fb->generation==device.generation);
    drm_presents++; drm_window=*w; drm_args=*a;
    return w->flags==R3D_WINDOW_ASYNC && drm_queue_async ? 1 : 0;   /* fx-anim3d round 3: the copy stayed queued */
}
/* fx-d3dsav round 5: drm.c's answer for the bound family (true: a DRM
 * driver without present_window). The per-family WGL tests call the real
 * one with each family's driver table. */
static bool no_window_present;
static unsigned window_present_queries;
bool drm_window_open_refused(const struct render3d_service *s)
{
    assert(locked && s==(void *)0x5000); window_present_queries++; return no_window_present;
}
/* fx-gpuhist round 19: the family's window_clip hook as drm.c hands it over (drm_window_clip_wanted/drm_window_clip). */
static bool clip_wanted, expect_locked;
static unsigned clip_calls, clip_queries;
static int clip_result;
static struct render3d_window clip_window;
static struct ciuki_w32_render3d_args clip_args;
bool drm_window_clip_wanted(const struct render3d_service *s)
{
    assert(locked && s==(void *)0x5000); clip_queries++; return clip_wanted;
}
int drm_window_clip(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,const struct render3d_window *w)
{
    assert(locked && s==(void *)0x5000 && pid==client.pid);
    clip_calls++; clip_window=*w; clip_args=*a; return clip_result;
}
static int fake_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb)
{
    (void)data; (void)bytes;
    assert(locked==expect_locked && s==(void *)0x5000 && (pid==client.pid || pid==desktop.pid) && fb->generation==device.generation);
    dispatches++; a->context=21; return 0;
}
#include "../../src/kernel/core/display_drawable.c"
/* fx-drmrender (d36b0299d): display_render_drm_live, the render-node client's
 * authority, reaches the credential checks of security_device.h. Its own test
 * is drm_render_client_test.c; this one never calls it, so reaching them fails. */
static void security_unused(const char *name)
{ fprintf(stderr,"display_drawable_test: unexpected %s\n",name); exit(1); }
bool security_process_live(const struct process *p) { (void)p; security_unused(__func__); return false; }
bool security_system(const struct process *p) { (void)p; security_unused(__func__); return false; }
const struct ciuki_credential *security_credential(const struct process *p) { (void)p; security_unused(__func__); return NULL; }

int render3d_native_prepare(void)
{
    assert(!locked);prepares++;
    if(prepare_changes_generation)device.generation++;
    return prepare_result;
}

static struct ciuki_w32_display_args call(uint32_t pid,uint32_t token,unsigned first,uint32_t address)
{
    return (struct ciuki_w32_display_args){.header={1,sizeof(struct ciuki_w32_display_args),W32_DISPLAY,0},
        .action=W32_DISPLAY_DRAWABLE,.pid=pid,.token=token,.generation=device.generation,.first=first,.address=address};
}
static void record(int x,int y,unsigned w,unsigned h,unsigned count,const struct ciuki_drawable_box *boxes)
{
    user_record=(struct ciuki_present_drawable){.version=CIUKI_DRAWABLE_VERSION,.size=sizeof(user_record),
        .x=x,.y=y,.width=w,.height=h,.count=count};
    for (unsigned i=0;i<count;i++) user_record.boxes[i]=boxes[i];
}
static struct ciuki_w32_render3d_args swap(uint32_t handle,unsigned w,unsigned h)
{
    return (struct ciuki_w32_render3d_args){.action=CIUKI_R3D_PRESENT_WINDOW,.context=3,.resource=4,
        .width=w,.height=h,.pitch=w*4,.token=handle,.generation=device.generation};
}

int main(void)
{
    void *service=(void *)0x5000;
    /* The record's validator: boxes inside the drawable and the screen, disjoint. */
    struct ciuki_drawable_box visible[2]={{100,50,300,250},{300,50,420,120}};
    record(100,50,320,240,2,visible);
    assert(!ciuki_present_drawable_valid(&user_record,640,480));
    struct ciuki_present_drawable bad=user_record; bad.boxes[1].x1=299;
    assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL);                  /* overlap */
    bad=user_record; bad.boxes[1].x2=421; assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL); /* outside drawable */
    bad=user_record; bad.x=-50; bad.boxes[0].x1=-10; assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL); /* off screen */
    bad=user_record; bad.count=CIUKI_DRAWABLE_BOXES+1; assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL);
    bad=user_record; bad.stamp=1; assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL);
    bad=user_record; bad.version=2; assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL);
    bad=user_record; bad.boxes[0].y2=bad.boxes[0].y1; assert(ciuki_present_drawable_valid(&bad,640,480)==-EINVAL);

    /* The copied-record rule shared with records.c. */
    struct ciuki_w32_display_args a=call(client.pid,0,0,0x1000);
    assert(ciuki_w32_display_record_valid(&a));
    a.address=0; assert(!ciuki_w32_display_record_valid(&a));
    a=call(client.pid,7,CIUKI_DRAWABLE_DESTROY,0); assert(ciuki_w32_display_record_valid(&a));
    a.address=0x1000; assert(!ciuki_w32_display_record_valid(&a));
    a=call(client.pid,0,CIUKI_DRAWABLE_DESTROY,0); assert(!ciuki_w32_display_record_valid(&a));
    a=call(client.pid,0,0,0x1000); a.count=1; assert(!ciuki_w32_display_record_valid(&a));
    a=call(client.pid,0,0,0x1000); a.generation=0; assert(!ciuki_w32_display_record_valid(&a));
    a=call(0,0,0,0x1000); assert(!ciuki_w32_display_record_valid(&a));
    a=call(client.pid,0,2,0x1000); assert(!ciuki_w32_display_record_valid(&a));

    /* Create: no boxes yet (the client has not swapped). */
    record(100,50,320,240,0,NULL);
    a=call(client.pid,0,0,0x1000);
    prepare_result=-EBUSY;
    assert(display_drawable_call(&desktop,&a)==-EBUSY && !a.token && !next_handle);
    prepare_result=-ETIMEDOUT;
    assert(display_drawable_call(&desktop,&a)==-ETIMEDOUT && !a.token && !next_handle);
    prepare_result=0;prepare_changes_generation=true;
    assert(display_drawable_call(&desktop,&a)==-ENODEV && a.generation==9 && !a.token && !next_handle);
    assert(device.generation==10 && prepares==3);
    prepare_changes_generation=false;device.generation=9;
    puts("PASS fx-nvvieux drawable preparation: no lock/token before POST, transient refusal, generation change requires fresh authority");
    a=call(client.pid,0,0,0x1000);
    assert(!display_drawable_call(&desktop,&a) && a.token && a.count);
    uint32_t handle=a.token, stamp=a.count;
    assert(strstr(last_log,"[display] drawable=create pid=5 ") && !wakes);
    /* A stale framebuffer generation or a bad record is refused. */
    a=call(client.pid,handle,0,0x1000); a.generation=8; assert(display_drawable_call(&desktop,&a)==-ENODEV);
    a=call(client.pid,handle,0,0x2000); assert(display_drawable_call(&desktop,&a)==-EFAULT);
    /* Only the desktop that created it, for the client it named. */
    a=call(client.pid,handle,0,0x1000); assert(display_drawable_call(&other,&a)==-ENOENT);
    a=call(other.pid,handle,0,0x1000); assert(display_drawable_call(&desktop,&a)==-ENOENT);

    /* A swap with no visible box copies nothing and succeeds. */
    struct ciuki_w32_render3d_args s=swap(handle,320,240);
    assert(!display_drawable_present(service,client.pid,&s) && !scanouts && s.levels==0 && s.kind==stamp);
    assert(strstr(last_log,"[display] drawable=first-frame pid=5 handle="));
    unsigned before_logs=logs;
    /* Only the owner swaps; a stale generation asks for a new drawable. */
    s=swap(handle,320,240); assert(display_drawable_present(service,other.pid,&s)==-EACCES);
    s=swap(handle,320,240); s.generation=8; assert(display_drawable_present(service,client.pid,&s)==-ENODEV);
    s=swap(handle+1,320,240); assert(display_drawable_present(service,client.pid,&s)==-EACCES);

    /* The client swapped: the desktop publishes the visible boxes. The
     * last frame is repainted there (exposure), on the worker. */
    record(100,50,320,240,2,visible);
    a=call(client.pid,handle,0,0x1000);
    assert(!display_drawable_call(&desktop,&a) && a.token==handle && a.count!=stamp && wakes==1);
    stamp=a.count;
    display_drawable_repaint(service);
    assert(scanouts==1 && last_pid==client.pid && last_window.count==2 && last_window.x==100 && last_window.y==50 &&
        last_window.box[1].x1==300 && last_window.box[1].y2==120 && last_args.context==3 && last_args.resource==4);
    display_drawable_repaint(service); assert(scanouts==1); /* once */
    s=swap(handle,320,240);
    assert(!display_drawable_present(service,client.pid,&s) && scanouts==2 && s.levels==2 && s.kind==stamp &&
        s.width==320 && s.height==240 && logs==before_logs);
    /* An unchanged publish neither restamps a repaint nor wakes the worker. */
    a=call(client.pid,handle,0,0x1000); assert(!display_drawable_call(&desktop,&a) && wakes==1);
    stamp=a.count;
    /* Resize: the swap reports the drawable's new size. */
    record(100,50,200,100,1,(struct ciuki_drawable_box[]){{100,50,300,150}});
    a=call(client.pid,handle,0,0x1000); assert(!display_drawable_call(&desktop,&a) && wakes==2);
    s=swap(handle,320,240);
    assert(!display_drawable_present(service,client.pid,&s) && s.width==200 && s.height==100 && s.levels==1);
    /* Not the desktop's display: no copy, the swap still completes. */
    unsigned n=scanouts;
    lease_active=true; s=swap(handle,320,240);
    assert(!display_drawable_present(service,client.pid,&s) && scanouts==n && s.levels==0);
    lease_active=false; presentable_grant=false; s=swap(handle,320,240);
    assert(!display_drawable_present(service,client.pid,&s) && scanouts==n && s.levels==0);
    presentable_grant=true;
    desktop.state=PROC_STOPPING; s=swap(handle,320,240);
    assert(!display_drawable_present(service,client.pid,&s) && scanouts==n);
    desktop.state=PROC_LIVE;
    /* A refused copy (stale receipt) reaches the caller. */
    scanout_result=-EOPNOTSUPP; s=swap(handle,320,240);
    assert(display_drawable_present(service,client.pid,&s)==-EOPNOTSUPP);
    scanout_result=0;

    /* At most DRAWABLES; destroy by its desktop only. */
    uint32_t handles[8]={handle}; record(0,0,64,64,0,NULL);
    for (unsigned i=1;i<8;i++) { a=call(client.pid,0,0,0x1000); assert(!display_drawable_call(&desktop,&a)); handles[i]=a.token; }
    a=call(client.pid,0,0,0x1000); assert(display_drawable_call(&desktop,&a)==-ENOSPC);
    a=call(client.pid,handles[7],CIUKI_DRAWABLE_DESTROY,0); assert(display_drawable_call(&other,&a)==-ENOENT);
    a=call(client.pid,handles[7],CIUKI_DRAWABLE_DESTROY,0);
    assert(!display_drawable_call(&desktop,&a) && strstr(last_log,"drawable=destroy pid=5 ") && strstr(last_log,"reason=desktop"));
    a=call(client.pid,handles[7],CIUKI_DRAWABLE_DESTROY,0); assert(display_drawable_call(&desktop,&a)==-ENOENT);
    /* The client's exit removes all of its drawables. */
    display_drawable_process_exit(&client);
    assert(strstr(last_log,"reason=exit"));
    s=swap(handle,320,240); assert(display_drawable_present(service,client.pid,&s)==-EACCES);
    a=call(client.pid,0,0,0x1000); assert(!display_drawable_call(&desktop,&a));
    /* So does the desktop's. */
    display_drawable_process_exit(&desktop);
    assert(strstr(last_log,"reason=desktop-exit"));
    s=swap(a.token,64,64); assert(display_drawable_present(service,client.pid,&s)==-EACCES);
    /* fx-glwindow, the windowed DRM client (static Mesa): authority is the
     * owned drawable; OPEN takes its size; rendering runs unlocked, the
     * window swap under the lock; lease presentations are refused. */
    record(40,30,320,240,1,(struct ciuki_drawable_box[]){{40,30,360,270}});
    a=call(client.pid,0,0,0x1000); assert(!display_drawable_call(&desktop,&a));
    uint32_t dh=a.token;
    assert(display_drawable_live(client.pid,dh,device.generation) && !display_drawable_live(other.pid,dh,device.generation) &&
        !display_drawable_live(client.pid,dh,8));
    struct ciuki_w32_render3d_args r={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=dh,.generation=device.generation,
        .width=320,.height=240,.bytes=sizeof(struct ciuki_drm_info)};
    /* fx-d3dsav round 5: a family whose DRM driver presents no windows
     * refuses the OPEN (no client, nothing dispatched), records it once and
     * counts it on the drawable; the drawable itself stays the desktop's. */
    no_window_present=true; unsigned logs_open=logs;
    assert(display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EOPNOTSUPP);
    assert(!dispatches && window_present_queries==1 && logs==logs_open+1 &&
        strstr(last_log,"[display] drawable=refused pid=5 handle=") &&
        strstr(last_log," request=open error=-95 reason=no-window-present"));
    assert(display_drawable_live(client.pid,dh,device.generation));
    /* Only OPEN asks: a stale size or another caller is refused first, the
     * client's other requests go to drm_dispatch (no client: EACCES there). */
    r.width=200; assert(display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EOPNOTSUPP);
    assert(window_present_queries==1 && logs==logs_open+1);
    r.width=320; assert(display_drawable_drm_control(service,other.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EACCES);
    assert(window_present_queries==1);
    r.kind=CIUKI_DRM_CONTROL; r.bytes=0;
    assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && dispatches==1 && window_present_queries==1);
    dispatches=0; no_window_present=false;
    r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=dh,.generation=device.generation,
        .width=320,.height=240,.bytes=sizeof(struct ciuki_drm_info)};
    /* fx-gpuhist round 25: a 16-bit window OPEN is no longer refused for its colour layout (round 24 refused a layout
     * that is not the desktop's here): it reaches drm_dispatch like any other, whatever the desktop's green width,
     * since drm.c converts the presents (tests/host/drm_present_convert_test.c). */
    r.format=16;
    assert(!display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch) && dispatches==1);
    dispatches=0; r.format=0;
    /* A family with a window present (Savage): the OPEN reaches drm_dispatch. */
    assert(!display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch) && dispatches==1);
    assert(window_present_queries==3 && logs==logs_open+1);
    r.width=200; assert(display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EOPNOTSUPP);
    r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_PRESENT,.token=dh,.generation=device.generation,.context=21};
    assert(display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch)==-EACCES && dispatches==1);
    r.kind=CIUKI_DRM_CONTROL; assert(display_drawable_drm_control(service,other.pid,&r,0,0,fake_dispatch)==-EACCES);
    r.kind=CIUKI_DRM_PRESENT_WINDOW; r.resource=CIUKI_DRM_FRONT;
    assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && drm_presents==1);
    assert(drm_window.x==40 && drm_window.y==30 && drm_window.count==1 && drm_window.box[0].x2==360 && r.levels==1 &&
        r.width==320 && r.height==240 && strstr(last_log,"client=drm"));
    /* fx-anim3d round 4 (item 6): a windowed client's swap gives the engine
     * back when its copy completed (no claim left parked before the desktop's presents). */
    assert(drm_window.flags==R3D_WINDOW_RELEASE);
    /* fx-gpuhist round 19 (lead decision 1): a CONTROL of a family that bounds the window (drm_driver window_clip)
     * runs under the drawable lock, after the boxes of this moment were handed to the family. */
    {
        unsigned c0=clip_calls, d1=dispatches, q0=clip_queries;
        clip_wanted=true; expect_locked=true;
        r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_CONTROL,.token=dh,.generation=device.generation,
            .context=21,.resource=1};
        assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch));
        assert(clip_calls==c0+1 && dispatches==d1+1 && !locked && clip_window.x==40 && clip_window.y==30 &&
            clip_window.count==1 && clip_window.box[0].x1==40 && clip_window.box[0].y1==30 && clip_window.box[0].x2==360 &&
            clip_window.box[0].y2==270 && clip_window.flags==0 && clip_args.token==dh && clip_args.context==21);
        r.kind=CIUKI_DRM_CONTROL_REF;
        assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && clip_calls==c0+2 && dispatches==d1+2);
        /* the family refuses the boxes: the request never reaches it */
        clip_result=-EACCES;
        assert(display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch)==-EACCES && clip_calls==c0+3 && dispatches==d1+2 && !locked);
        clip_result=0;
        /* nothing visible (a lease owns the screen, the desktop may not draw): count 0, the family still hears it */
        lease_active=true;
        assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && clip_window.count==0 && clip_calls==c0+4);
        lease_active=false;
        /* another process's drawable, a stale generation: refused before the family hears anything */
        assert(display_drawable_drm_control(service,other.pid,&r,0,0,fake_dispatch)==-EACCES && clip_calls==c0+4);
        r.generation=device.generation-1; assert(display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch)<0 && clip_calls==c0+4);
        r.generation=device.generation;
        /* every other request kind runs unlocked and never carries boxes (they write the client's own heap) */
        expect_locked=false;
        r.kind=CIUKI_DRM_UPLOAD; assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && clip_calls==c0+4);
        r.kind=CIUKI_DRM_READ; assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && clip_calls==c0+4);
        r.kind=CIUKI_DRM_CLOSE; assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && clip_calls==c0+4);
        /* a family without the hook: CONTROL is unlocked and as before */
        assert(clip_queries>q0);   /* asked under the lock for every CONTROL of a window */
        clip_wanted=false; r.kind=CIUKI_DRM_CONTROL;
        assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && clip_calls==c0+4 && !locked);
        expect_locked=false;
    }
    /* Moved: the last front plane is repainted at the new place. */
    record(60,30,320,240,1,(struct ciuki_drawable_box[]){{60,30,380,270}});
    a=call(client.pid,dh,0,0x1000); assert(!display_drawable_call(&desktop,&a));
    display_drawable_repaint(service);
    /* round 22: the repaint, and only the repaint, is named so (a family with one picture skips it while the client's next
     * frame is begun); the client's swap above carried RELEASE alone */
    assert(drm_presents==2 && drm_window.x==60 && drm_args.resource==CIUKI_DRM_FRONT && drm_args.context==21 &&
           drm_window.flags==(R3D_WINDOW_RELEASE|R3D_WINDOW_REPAINT));
    display_drawable_process_exit(&client);
    assert(!display_drawable_live(client.pid,dh,device.generation));
    display_drawable_barrier();
    assert(!locked);
    puts("PASS fx-glwindow drawable authority, record rules, stamps, swap boxes, exposure repaint, display refusal, exit, windowed DRM client; fx-d3dsav round 5: OPEN refused on a family without window presents; fx-gpuhist round 19: CONTROL of a clip-bound family under the lock with the boxes of the moment");

    /* fx-anim3d: the desktop's own animation client. Authority: the live
     * supervisor desktop with a presentable grant of this generation and
     * the desktop token, nothing else. */
    const uint32_t T=CIUKI_DRM_DESKTOP_TOKEN, G=device.generation;
    assert(display_desktop_drm_live(desktop.pid,T,G));
    assert(!display_desktop_drm_live(client.pid,T,G) && !display_desktop_drm_live(0,T,G));   /* not the desktop */
    assert(!display_desktop_drm_live(desktop.pid,dh,G) && !display_desktop_drm_live(desktop.pid,T,8));
    lease_active=true; assert(!display_desktop_drm_live(desktop.pid,T,G)); lease_active=false;   /* a game's lease */
    presentable_grant=false; assert(!display_desktop_drm_live(desktop.pid,T,G)); presentable_grant=true;   /* DOS full screen, hand-off */
    desktop.state=PROC_STOPPING; assert(!display_desktop_drm_live(desktop.pid,T,G)); desktop.state=PROC_LIVE;
    device.present=false; assert(!display_desktop_drm_live(desktop.pid,T,G)); device.present=true;
    /* OPEN takes the screen's size; rendering requests run unlocked. */
    unsigned d0=dispatches;
    r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,.token=T,.generation=G,
        .width=640,.height=480,.bytes=sizeof(struct ciuki_drm_info)};
    assert(!display_desktop_drm_control(service,desktop.pid,&r,user_memory_stub,r.bytes,fake_dispatch) && dispatches==d0+1);
    r.width=320; assert(display_desktop_drm_control(service,desktop.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EOPNOTSUPP);
    r.width=640; assert(display_desktop_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EACCES);
    r.generation=8; assert(display_desktop_drm_control(service,desktop.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EACCES ||
        display_desktop_drm_control(service,desktop.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-ENODEV);
    r.generation=G; r.token=dh; assert(display_desktop_drm_control(service,desktop.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EACCES);
    r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_CONTROL,.token=T,.generation=G,.context=21};
    assert(!display_desktop_drm_control(service,desktop.pid,&r,0,0,fake_dispatch) && dispatches==d0+2);
    /* A lease presentation or a window's swap is never the desktop's. */
    unsigned p0=drm_presents;
    r.kind=CIUKI_DRM_PRESENT; assert(display_desktop_drm_control(service,desktop.pid,&r,0,0,fake_dispatch)==-EACCES);
    r.kind=CIUKI_DRM_PRESENT_PLANE; assert(display_desktop_drm_control(service,desktop.pid,&r,0,0,fake_dispatch)==-EACCES);
    r.kind=CIUKI_DRM_PRESENT_WINDOW; assert(display_desktop_drm_control(service,desktop.pid,&r,0,0,fake_dispatch)==-EACCES);
    /* Nor a READ of its heap (the desktop only presents what it drew). */
    r.kind=CIUKI_DRM_READ; r.bytes=64; assert(display_desktop_drm_control(service,desktop.pid,&r,user_memory_stub,64,fake_dispatch)==-EACCES);
    r.bytes=0;
    assert(drm_presents==p0 && dispatches==d0+2);
    /* PRESENT_BOXES: the named plane into screen boxes, under the lock,
     * at the same place (the client is the screen), no payload below. */
    struct ciuki_present_drawable boxes={.version=CIUKI_DRAWABLE_VERSION,.size=sizeof(boxes),.width=640,.height=480,.count=2,
        .boxes={{0,0,640,100},{200,100,440,380}}};
    unsigned logs_before=logs;
    r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_PRESENT_BOXES,.token=T,.generation=G,.context=21,
        .resource=CIUKI_DRM_FRONT,.bytes=sizeof(boxes)};
    assert(!display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch));
    assert(drm_presents==p0+1 && r.levels==2 && drm_window.x==0 && drm_window.y==0 && drm_window.count==2 &&
        drm_window.flags==R3D_WINDOW_RELEASE && r.format==0 &&
        drm_window.box[1].x1==200 && drm_window.box[1].y2==380 && drm_args.bytes==0 && drm_args.resource==CIUKI_DRM_FRONT &&
        drm_args.token==T && logs==logs_before+1 && strstr(last_log,"desktop-3d first-frame pid=2 boxes=2 plane=front"));
    r.resource=CIUKI_DRM_BACK; assert(!display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch));
    assert(drm_presents==p0+2 && drm_args.resource==CIUKI_DRM_BACK && logs==logs_before+1);
    /* Bad records copy nothing. */
    r.resource=CIUKI_DRM_DEPTH; assert(display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch)==-EINVAL);
    r.resource=CIUKI_DRM_FRONT;
    struct ciuki_present_drawable wrong=boxes; wrong.boxes[1].x1=100; wrong.boxes[1].y1=50;   /* overlap */
    assert(display_desktop_drm_control(service,desktop.pid,&r,&wrong,sizeof(wrong),fake_dispatch)==-EINVAL);
    wrong=boxes; wrong.x=10; wrong.boxes[0].x1=10; assert(display_desktop_drm_control(service,desktop.pid,&r,&wrong,sizeof(wrong),fake_dispatch)==-EINVAL);
    wrong=boxes; wrong.width=320; assert(display_desktop_drm_control(service,desktop.pid,&r,&wrong,sizeof(wrong),fake_dispatch)==-EINVAL);
    wrong=boxes; wrong.boxes[1].y2=481; assert(display_desktop_drm_control(service,desktop.pid,&r,&wrong,sizeof(wrong),fake_dispatch)==-EINVAL);
    assert(display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes)-4,fake_dispatch)==-EINVAL);
    assert(drm_presents==p0+2 && strstr(last_log,"desktop-3d refused pid=2 error=-22 count=1"));
    /* fx-anim3d round 3: no box is the finish (the client's queued work
     * completes and the engine goes back to the 2D owner): no frame. */
    wrong=boxes; wrong.count=0; assert(!display_desktop_drm_control(service,desktop.pid,&r,&wrong,sizeof(wrong),fake_dispatch) &&
        r.levels==0 && drm_presents==p0+3 && drm_window.count==0 && drm_window.flags==R3D_WINDOW_FINISH);
    /* CIUKI_DRM_PRESENT_ASYNC: the copy may stay queued (the reply says so);
     * a synchronous copy gives the engine back; other format bits refused. */
    r.format=CIUKI_DRM_PRESENT_ASYNC; drm_queue_async=1;
    assert(!display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch) &&
        drm_presents==p0+4 && drm_window.flags==R3D_WINDOW_ASYNC && r.levels==2 && r.format==CIUKI_DRM_PRESENT_ASYNC);
    r.format=CIUKI_DRM_PRESENT_ASYNC; drm_queue_async=0;   /* (no retained ring: completed) */
    assert(!display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch) &&
        drm_presents==p0+5 && drm_window.flags==R3D_WINDOW_ASYNC && r.format==0);
    r.format=2; assert(display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch)==-EINVAL && drm_presents==p0+5);
    r.format=0; p0+=3;
    /* A lease or a suspended grant refuses the copy (the worker then reaps the client). */
    lease_active=true; assert(display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch)==-EACCES);
    lease_active=false; presentable_grant=false;
    assert(display_desktop_drm_control(service,desktop.pid,&r,&boxes,sizeof(boxes),fake_dispatch)==-EACCES);
    presentable_grant=true; assert(drm_presents==p0+2 && !locked);
    /* fx-drmrender: a render client lives while its process is a live process of an interactive session or a
     * system process; the lease, the grant and the generation do not change the answer. */
    const uint32_t rt=CIUKI_DRM_RENDER_TOKEN;
    assert(display_render_drm_live(client.pid,rt,1) && display_render_drm_live(desktop.pid,rt,99));
    assert(display_render_drm_live(service_process.pid,rt,1) && !display_render_drm_live(other.pid,rt,1));
    assert(!display_render_drm_live(client.pid,rt-1,1) && !display_render_drm_live(0,rt,1) &&
        !display_render_drm_live(42,rt,1));
    lease_active=true; presentable_grant=false;
    assert(display_render_drm_live(client.pid,rt,1));
    lease_active=false; presentable_grant=true;
    client.state=PROC_ZOMBIE; assert(!display_render_drm_live(client.pid,rt,1));
    client.state=PROC_STOPPING; assert(!display_render_drm_live(client.pid,rt,1));
    client.state=PROC_LIVE; service_process.state=PROC_ZOMBIE;
    assert(!display_render_drm_live(service_process.pid,rt,1));
    service_process.state=PROC_LIVE;
    puts("PASS fx-drmrender render-node authority: interactive-session or system process, live only; lease, grant "
         "and generation do not change it");
    puts("PASS fx-anim3d desktop client authority, screen-sized OPEN, lease presentations refused, PRESENT_BOXES plane copies and record rules, lease refusal; round 3: the finish, asynchronous copies and their reply, synchronous copies give the engine back");
    return 0;
}
