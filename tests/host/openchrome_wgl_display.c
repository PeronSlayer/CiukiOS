/* Review r1 finding 6 (fx-chromefin part 9): the production drawable module
 * (src/kernel/core/display_drawable.c, linked unchanged) for the canonical
 * OpenChrome WGL composition. This unit is the fake compositor: one desktop
 * process publishing one window drawable for the client, the presentable
 * grant, and the transport's routing of a windowed client's request
 * (render3d_transport.c direct_control: display_drawable_live, then
 * display_drawable_drm_control with drm_worker_dispatch). Only the process,
 * grant and lock services around the module are modelled.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/present_abi.h>
#include <ciuki/security_device.h>
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"

int display_drawable_call(struct process *, struct ciuki_w32_display_args *);
bool display_drawable_live(uint32_t, uint32_t, uint32_t);
int display_drawable_drm_control(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t,
    int (*)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *));

static struct process desktop={.pid=2,.state=PROC_LIVE}, client={.pid=10,.state=PROC_LIVE};
static const struct fb_device *frame;
static struct ciuki_present_drawable record;
static bool presentable=true, drawable_locked;
static unsigned worker_wakes, routed;

const struct fb_device *fbdev_get(void) { assert(frame);return frame; }
struct process *proc_find(uint32_t pid)
{ return pid==desktop.pid ? &desktop : pid==client.pid ? &client : NULL; }
uint32_t supervisor_desktop_pid(void) { return desktop.pid; }
bool grants_display_presentable(const struct process *p) { return p==&desktop && presentable; }
bool display_present_active(void) { return false; }
void display_worker_wake(void) { worker_wakes++; }
/* display_desktop_drm_live / display_render_drm_live (unused here, kept
 * resolvable): no session credential, no system process. */
const struct ciuki_credential *security_credential(const struct process *p) { (void)p;return NULL; }
bool security_process_live(const struct process *p) { return p && p->state==PROC_LIVE; }
bool security_system(const struct process *p) { (void)p;return false; }
/* Records are bounded: the last line and a count, never written under the
 * drawable lock (display_drawable.c drops it around every klog). */
static char last_record[256];
static unsigned records;
void klog(const char *fmt,...)
{
    va_list ap;va_start(ap,fmt);vsnprintf(last_record,sizeof(last_record),fmt,ap);va_end(ap);records++;
}
void kmutex_lock(struct kmutex *m) { (void)m;assert(!drawable_locked);drawable_locked=true; }
void kmutex_unlock(struct kmutex *m) { (void)m;assert(drawable_locked);drawable_locked=false; }
int copy_from_user(void *dst,uint32_t base,uint32_t n)
{
    if(base!=0x1000 || n!=sizeof(record))return -EFAULT;
    memcpy(dst,&record,n);return 0;
}
void chrome_window_frame(const struct fb_device *fb) { frame=fb; }
void chrome_window_presentable(bool on) { presentable=on; }
bool chrome_window_locked(void) { return drawable_locked; }
/* The desktop's W32_DISPLAY_DRAWABLE: create (token 0) or update the
 * client's drawable; *token receives its handle. */
int chrome_window_publish(uint32_t *token,int x,int y,unsigned width,unsigned height,
                          unsigned count,const int32_t (*boxes)[4])
{
    record=(struct ciuki_present_drawable){.version=CIUKI_DRAWABLE_VERSION,.size=sizeof(record),
        .x=x,.y=y,.width=width,.height=height,.count=count};
    for(unsigned i=0;i<count;i++)
        record.boxes[i]=(struct ciuki_drawable_box){boxes[i][0],boxes[i][1],boxes[i][2],boxes[i][3]};
    struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},.action=W32_DISPLAY_DRAWABLE,
        .pid=client.pid,.token=*token,.generation=frame->generation,.address=0x1000};
    int e=display_drawable_call(&desktop,&a);
    if(!e)*token=a.token;
    return e;
}
int chrome_window_destroy(uint32_t token)
{
    struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},.action=W32_DISPLAY_DRAWABLE,
        .pid=client.pid,.token=token,.generation=frame->generation,.first=CIUKI_DRAWABLE_DESTROY};
    return display_drawable_call(&desktop,&a);
}
/* render3d_transport.c drm_worker_dispatch. */
static int worker_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,
                           const struct fb_device *fb)
{ assert(fb->generation==frame->generation);return drm_dispatch(s,pid,a,data,bytes,fb,true); }
/* render3d_transport.c direct_control and the worker's request path for a
 * windowed client: its drawable must be live, then the drawable module
 * decides (the lock and the clip for the families that want one). */
int chrome_window_route(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                        void *data,uint32_t bytes,const struct fb_device *fb)
{
    (void)fb;routed++;
    if(!display_drawable_live(pid,a->token,a->generation))return -EACCES;
    int e=display_drawable_drm_control(s,pid,a,data,bytes,worker_dispatch);
    assert(!drawable_locked);
    return e;
}
/* The same dispatch without the drawable module (no lock, no clip): what a
 * windowed client's request would be if the routing skipped it. */
int chrome_window_unclipped(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                            void *data,uint32_t bytes,const struct fb_device *fb)
{ return worker_dispatch(s,pid,a,data,bytes,fb); }
unsigned chrome_window_routed(void) { return routed; }
/* drm_reap's liveness callback for an exited client. */
bool chrome_window_client_gone(uint32_t pid,uint32_t token,uint32_t generation)
{ (void)pid;(void)token;(void)generation;return false; }
