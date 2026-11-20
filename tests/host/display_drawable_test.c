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
static char last_log[256];
static struct ciuki_present_drawable user_record;
static struct ciuki_drm_info user_memory_stub[1];

const struct fb_device *fbdev_get(void) { return &device; }
struct process *proc_find(uint32_t pid)
{ return pid==desktop.pid ? &desktop : pid==client.pid ? &client : pid==other.pid ? &other : NULL; }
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
static struct render3d_window drm_window;
static struct ciuki_w32_render3d_args drm_args;
int drm_present_window(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                       const struct fb_device *fb,const struct render3d_window *w)
{
    assert(locked && s==(void *)0x5000 && pid==client.pid && fb->generation==device.generation);
    drm_presents++; drm_window=*w; drm_args=*a; return 0;
}
static int fake_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb)
{
    (void)data; (void)bytes;
    assert(!locked && s==(void *)0x5000 && pid==client.pid && fb->generation==device.generation);
    dispatches++; a->context=21; return 0;
}
#include "../../src/kernel/core/display_drawable.c"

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
    assert(!display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch) && dispatches==1);
    r.width=200; assert(display_drawable_drm_control(service,client.pid,&r,user_memory_stub,r.bytes,fake_dispatch)==-EOPNOTSUPP);
    r=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_PRESENT,.token=dh,.generation=device.generation,.context=21};
    assert(display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch)==-EACCES && dispatches==1);
    r.kind=CIUKI_DRM_CONTROL; assert(display_drawable_drm_control(service,other.pid,&r,0,0,fake_dispatch)==-EACCES);
    r.kind=CIUKI_DRM_PRESENT_WINDOW; r.resource=CIUKI_DRM_FRONT;
    assert(!display_drawable_drm_control(service,client.pid,&r,0,0,fake_dispatch) && drm_presents==1);
    assert(drm_window.x==40 && drm_window.y==30 && drm_window.count==1 && drm_window.box[0].x2==360 && r.levels==1 &&
        r.width==320 && r.height==240 && strstr(last_log,"client=drm"));
    /* Moved: the last front plane is repainted at the new place. */
    record(60,30,320,240,1,(struct ciuki_drawable_box[]){{60,30,380,270}});
    a=call(client.pid,dh,0,0x1000); assert(!display_drawable_call(&desktop,&a));
    display_drawable_repaint(service);
    assert(drm_presents==2 && drm_window.x==60 && drm_args.resource==CIUKI_DRM_FRONT && drm_args.context==21);
    display_drawable_process_exit(&client);
    assert(!display_drawable_live(client.pid,dh,device.generation));
    display_drawable_barrier();
    assert(!locked);
    puts("PASS fx-glwindow drawable authority, record rules, stamps, swap boxes, exposure repaint, display refusal, exit, windowed DRM client");
    return 0;
}
