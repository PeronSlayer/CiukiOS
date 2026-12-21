/* fx-glwindow: GPU-owned window regions (the DRI1 drawable model).
 *
 * Under X.Org DRI1 the X server keeps each GL window's visible region
 * (its clipList) and a stamp that changes whenever that region changes
 * (xserver 1.7 hw/xfree86/dri/dri.c DRIClipNotify, DRIGetDrawableInfo,
 * drmUpdateDrawableInfo); the client's swap carries the cliprects
 * (Mesa 7.11.2 savageioctl.c savageFlushCmdBuf) and the DRM copies the
 * back buffer to the screen once per clip box (Linux v6.1
 * drivers/gpu/drm/savage/savage_state.c savage_dispatch_swap). A Windows 98
 * ICD does the same through the DirectDraw clipper of the primary surface.
 *
 * Here the desktop publishes, per GL client window, the drawable's screen
 * position and its visible boxes (W32_DISPLAY_DRAWABLE); a client swap
 * (CIUKI_R3D_PRESENT_WINDOW) names the drawable by handle and the kernel
 * copies the completed frame box by box. The boxes are read under this
 * module's mutex, which the desktop's update also takes: once an update
 * returns, no swap can still use the previous boxes, so the desktop may
 * draw a menu over a region it just withdrew. A changed region is
 * repainted from the last completed frame on the display worker (the
 * exposure that DRI1 leaves to the client's redraw).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/fbdev.h>
#include <ciuki/present_abi.h>
#include <ciuki/supervisor.h>
#include <ciuki/security_device.h>
#include "../drivers/video/render3d.h"
#include "../drivers/video/drm/drm.h"

#define DRAWABLES 8u
struct drawable {
    bool live, repaint, presented;
    uint32_t handle, owner, desktop, generation, stamp;
    int32_t x, y;
    uint32_t width, height;
    unsigned count;
    struct ciuki_drawable_box boxes[CIUKI_DRAWABLE_BOXES];
    /* The last completed swap's owned copy, repainted after an exposure;
     * drm: a windowed DRM client's swap (its intact front plane instead). */
    uint32_t context, resource, frame_width, frame_height, frame_generation;
    bool drm;
    uint32_t frames, repaints, refused;
};
static struct drawable table[DRAWABLES];
static uint32_t next_handle, next_stamp;
/* Lock order: drawable -> framebuffer presenter (render3d enter). Never
 * nested with the lease lock. */
static struct kmutex lock = KMUTEX_CLASS("display.drawable", KMUTEX_LEVEL_OUTER);
extern int render3d_native_prepare(void) __attribute__((weak));

static struct drawable *find(uint32_t handle)
{
    for (unsigned i=0;handle && i<DRAWABLES;i++)
        if (table[i].live && table[i].handle==handle) return &table[i];
    return 0;
}
static void place(struct render3d_window *w, const struct drawable *d)
{
    *w=(struct render3d_window){.x=d->x,.y=d->y,.count=d->count};
    for (unsigned i=0;i<d->count;i++) {
        w->box[i].x1=d->boxes[i].x1; w->box[i].y1=d->boxes[i].y1;
        w->box[i].x2=d->boxes[i].x2; w->box[i].y2=d->boxes[i].y2;
    }
}
/* The desktop's display may receive the swap now: the publishing desktop
 * is still the live supervisor desktop with a presentable grant, no lease
 * or DOS full screen owns the screen, and the mode is the drawable's. */
static bool presentable(const struct drawable *d)
{
    struct process *desktop=proc_find(d->desktop);
    return desktop && desktop->state==PROC_LIVE && desktop->pid==supervisor_desktop_pid() &&
        grants_display_presentable(desktop) && !display_present_active() &&
        fbdev_get()->present && fbdev_get()->generation==d->generation;
}
static void drop(struct drawable *d, const char *why)
{
    uint32_t pid=d->owner, handle=d->handle, frames=d->frames, repaints=d->repaints, refused=d->refused;
    *d=(struct drawable){0};
    kmutex_unlock(&lock);
    klog("[display] drawable=destroy pid=%u handle=%u frames=%u repaints=%u refused=%u reason=%s",
        pid,handle,frames,repaints,refused,why);
    kmutex_lock(&lock);
}
int display_drawable_call(struct process *desktop, struct ciuki_w32_display_args *a)
{
    if (!desktop || !a->pid) return -EINVAL;
    if (a->first==CIUKI_DRAWABLE_DESTROY) {
        kmutex_lock(&lock);
        struct drawable *d=find(a->token);
        int e=!d || d->desktop!=desktop->pid || d->owner!=a->pid ? -ENOENT : 0;
        if (!e) drop(d,"desktop");
        kmutex_unlock(&lock);
        return e;
    }
    struct ciuki_present_drawable r;
    int e=copy_from_user(&r,a->address,sizeof(r));
    if (e) return e;
    const struct fb_device *fb=fbdev_get();
    if (!fb->present || a->generation!=fb->generation) return -ENODEV;
    if ((e=ciuki_present_drawable_valid(&r,fb->width,fb->height))) return e;
    /* A first native render owner may need exclusive POST before it can
     * publish this drawable's authority. No token is created or retagged
     * across that generation change; the desktop refreshes its grant. */
    if (!a->token && render3d_native_prepare) {
        e=render3d_native_prepare();
        if (e==-EBUSY || e==-ETIMEDOUT) return e;
        if (a->generation!=fbdev_get()->generation) return -ENODEV;
    }
    kmutex_lock(&lock);
    struct drawable *d=0;
    bool created=false;
    if (a->token) {
        d=find(a->token);
        if (!d || d->desktop!=desktop->pid || d->owner!=a->pid) e=-ENOENT;
    } else {
        for (unsigned i=0;i<DRAWABLES && !d;i++) if (!table[i].live) d=&table[i];
        if (!d) e=-ENOSPC;
        else {
            *d=(struct drawable){.live=true,.owner=a->pid,.desktop=desktop->pid};
            do d->handle=++next_handle; while (!d->handle || find(d->handle)!=d);
            created=true;
        }
    }
    bool wake=false;
    if (!e) {
        bool moved=d->x!=r.x || d->y!=r.y || d->count!=r.count ||
            memcmp(d->boxes,r.boxes,r.count*sizeof(r.boxes[0])) || d->generation!=a->generation;
        d->generation=a->generation; d->x=r.x; d->y=r.y; d->width=r.width; d->height=r.height;
        d->count=r.count; memcpy(d->boxes,r.boxes,r.count*sizeof(r.boxes[0]));
        if (!++next_stamp) next_stamp=1;
        d->stamp=next_stamp;
        /* Exposure: the new boxes are shown from the last completed frame. */
        if (moved && d->presented && d->count) d->repaint=wake=true;
        a->token=d->handle; a->count=d->stamp;
    }
    uint32_t handle=d && !e ? d->handle : 0;
    kmutex_unlock(&lock);
    if (wake) display_worker_wake();
    if (created)
        klog("[display] drawable=create pid=%u handle=%u x=%d y=%d width=%u height=%u boxes=%u generation=%u",
            a->pid,handle,r.x,r.y,r.width,r.height,r.count,a->generation);
    return e;
}
/* CIUKI_R3D_PRESENT_WINDOW on the display worker, after the fence and the
 * owned-linear proof (render3d_transport_dispatch). */
int display_drawable_present(void *service, uint32_t pid, struct ciuki_w32_render3d_args *a)
{
    kmutex_lock(&lock);
    struct drawable *d=find(a->token);
    int e=!d || d->owner!=pid ? -EACCES : d->generation!=a->generation ? -ENODEV : 0;
    bool first=false;
    unsigned copied=0;
    uint32_t handle=a->token, stamp=0, width=0, height=0;
    if (!e) {
        if (d->count && presentable(d)) {
            struct render3d_window w; place(&w,d);
            struct fb_device f=*fbdev_get();
            e=render3d_scanout_window(service,pid,a,&f,&w,&copied);
        }
        if (!e) {
            d->context=a->context; d->resource=a->resource; d->frame_width=a->width;
            d->frame_height=a->height; d->frame_generation=a->generation;
            d->frames++; first=!d->presented; d->presented=true; d->repaint=false;
        } else d->refused++;
        stamp=d->stamp; width=d->width; height=d->height;
    }
    kmutex_unlock(&lock);
    if (!e) { a->kind=stamp; a->levels=copied; a->width=width; a->height=height; }
    if (first)
        klog("[display] drawable=first-frame pid=%u handle=%u boxes=%u width=%u height=%u",
            pid,handle,copied,width,height);
    return e;
}
/* fx-glwindow, the windowed DRM client (static Mesa): its token is the
 * drawable handle. Live while the caller owns the drawable of this
 * framebuffer generation (the lease's display_present_drm_live twin). */
bool display_drawable_live(uint32_t pid, uint32_t handle, uint32_t generation)
{
    kmutex_lock(&lock);
    struct drawable *d=find(handle);
    bool live=d && d->owner==pid && d->generation==generation && generation==fbdev_get()->generation;
    kmutex_unlock(&lock);
    return live;
}
/* fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.37): the caller's
 * window region still exists, whatever its generation. While the display's
 * device is away (a DOS full screen) and until the desktop publishes the
 * region at the new generation, a DRM client kept across that change (its
 * device's lease epoch, drm.h drm_carry) keeps its file instead of being
 * reaped (render3d_transport.c reap_live); destroying the region or the
 * owner's exit ends it as before. No side effect. */
bool display_drawable_kept(uint32_t pid, uint32_t handle)
{
    kmutex_lock(&lock);
    struct drawable *d=find(handle);
    bool kept=d && d->owner==pid;
    kmutex_unlock(&lock);
    return kept;
}
/* DRM requests of a windowed client on the display worker. OPEN takes the
 * drawable's size (Mesa's DRI drawable: x/y 0 in its private buffers, the
 * kernel owns the screen position). Rendering requests touch only the
 * client's private heap and run without the drawable lock; PRESENT_WINDOW
 * writes the screen and runs under it, as the render3d windowed swap.
 *
 * fx-d3dsav round 5 (lead decision 2026-11-23 02:20 item 1): OPEN is
 * refused (EOPNOTSUPP) when the bound family's DRM driver has no
 * present_window. Such a client could render but none of its swaps could
 * reach the window (drm_present_window: EOPNOTSUPP on every frame); refused
 * at OPEN, opengl32 keeps the window on its software provider (WGL's
 * provider choice is final per HGLRC), as a Windows 98 OpenGL ICD that
 * cannot draw into a window leaves the window to the generic
 * implementation (PFD_GENERIC_FORMAT). One record per refused OPEN. */
int display_drawable_drm_control(void *service, uint32_t pid, struct ciuki_w32_render3d_args *r,
    void *data, uint32_t bytes,
    int (*dispatch)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *))
{
    kmutex_lock(&lock);
    struct drawable *d=find(r->token);
    int e=!d || d->owner!=pid ? -EACCES : d->generation!=r->generation ? -ENODEV : 0;
    if (!e && r->kind==CIUKI_DRM_OPEN && (r->width!=d->width || r->height!=d->height)) e=-EOPNOTSUPP;
    /* fx-gpuhist round 25: a 16-bit window whose colour layout is not the desktop's (5:6:5 vs 5:5:5) is admitted:
     * drm.c converts every present of it (round 24 refused it here). */
    bool no_window_present=!e && r->kind==CIUKI_DRM_OPEN && drm_window_open_refused(service);
    if (no_window_present) { e=-EOPNOTSUPP; d->refused++; }
    /* fx-gpuhist round 19 (lead decision 1): a CONTROL of a family whose verifier enforces the window's boxes
     * (render3d_backend drm_window_clip: ViRGE, Trident, Riva 128) runs under this lock, after the boxes of this very
     * moment were handed to the family: the desktop cannot move or cover the window between the verification
     * and the hardware write (DRI1 held the hardware lock for the same reason). The desktop's own drawable
     * update waits for the request, which the family bounds (its drain deadlines). */
    if (!e && (r->kind==CIUKI_DRM_CONTROL || r->kind==CIUKI_DRM_CONTROL_REF) && drm_window_clip_wanted(service,r)) {
        struct render3d_window w; place(&w,d);
        w.flags=0;
        if (!d->count || !presentable(d)) w.count=0;   /* nothing of the window may be written */
        e=drm_window_clip(service,pid,r,&w);
        if (!e) {
            struct fb_device f=*fbdev_get();
            e=dispatch(service,pid,r,data,bytes,&f);
        }
        kmutex_unlock(&lock);
        return e;
    }
    if (e || r->kind!=CIUKI_DRM_PRESENT_WINDOW) {
        bool present_kind=r->kind==CIUKI_DRM_PRESENT || r->kind==CIUKI_DRM_PRESENT_PLANE;
        kmutex_unlock(&lock);
        if (no_window_present)
            klog("[display] drawable=refused pid=%u handle=%u request=open error=%d reason=no-window-present",
                pid,r->token,e);
        if (e) return e;
        /* A lease presentation is never a windowed client's. */
        if (present_kind) return -EACCES;
        struct fb_device f=*fbdev_get();
        return dispatch(service,pid,r,data,bytes,&f);
    }
    bool first=false;
    unsigned copied=0;
    if (d->count && presentable(d)) {
        struct render3d_window w; place(&w,d);
        /* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 6): the swap
         * gives the engine back once its copy completed, as the desktop's own
         * synchronous copy does (R3D_WINDOW_RELEASE), instead of leaving the
         * claim parked until the display worker's release (20 ms), during
         * which the desktop's presents were refused: an X server's DRI2 swap
         * is a copy the server makes among its own requests, and it stalls no
         * other client (xorg-server 1.7.7 hw/xfree86/dri2/dri2.c 312-339
         * DRI2CopyRegion: the driver's CopyRegion, a blit in the server's own
         * command stream). */
        w.flags=R3D_WINDOW_RELEASE;
        struct fb_device f=*fbdev_get();
        e=drm_present_window(service,pid,r,&f,&w);
        if (!e) copied=d->count;
    } else if (r->bytes || (r->resource!=CIUKI_DRM_FRONT && r->resource!=CIUKI_DRM_BACK)) e=-EINVAL;
    if (!e) {
        d->drm=true; d->context=r->context; d->resource=CIUKI_DRM_FRONT; d->frame_generation=r->generation;
        d->frames++; first=!d->presented; d->presented=true; d->repaint=false;
        r->levels=copied; r->ordinal_lo=d->stamp; r->width=d->width; r->height=d->height;
    } else d->refused++;
    uint32_t handle=d->handle, width=d->width, height=d->height;
    kmutex_unlock(&lock);
    if (first)
        klog("[display] drawable=first-frame pid=%u handle=%u boxes=%u width=%u height=%u client=drm",
            pid,handle,copied,width,height);
    return e;
}
/* Display worker: show the last completed frame in a drawable whose boxes
 * changed (moved, uncovered, restored). A frame the client already started
 * to overwrite has no completed-copy receipt and is skipped; its own swap
 * follows. */
void display_drawable_repaint(void *service)
{
    kmutex_lock(&lock);
    for (unsigned i=0;i<DRAWABLES;i++) {
        struct drawable *d=&table[i];
        if (!d->live || !d->repaint) continue;
        d->repaint=false;
        if (!d->presented || !d->count || !presentable(d) || d->frame_generation!=d->generation) continue;
        struct render3d_window w; place(&w,d);
        struct fb_device f=*fbdev_get();
        unsigned copied=0;
        if (d->drm) {
            /* The intact front plane holds the last swapped frame. */
            struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_PRESENT_WINDOW,
                .context=d->context,.resource=CIUKI_DRM_FRONT,.generation=d->frame_generation,.token=d->handle};
            w.flags=R3D_WINDOW_RELEASE|R3D_WINDOW_REPAINT;   /* fx-anim3d round 4: as the client's own swap; round 22: and named a repaint */
            if (!drm_present_window(service,d->owner,&a,&f,&w)) d->repaints++;
            continue;
        }
        struct ciuki_w32_render3d_args a={.context=d->context,.resource=d->resource,.width=d->frame_width,
            .height=d->frame_height,.pitch=d->frame_width*4,.generation=d->frame_generation,.token=d->handle};
        if (!render3d_scanout_window(service,d->owner,&a,&f,&w,&copied) && copied) d->repaints++;
    }
    kmutex_unlock(&lock);
}
/* fx-anim3d: the desktop's own animation client (docs/design/window-
 * animations.md section 16). A DRI1 X server owns the front buffer and the
 * cliprects; a compositor on Linux opens the DRM device itself. Here the
 * supervisor desktop, while its display grant is presentable (no lease, DOS
 * full screen, session hand-off or concealment), may open one screen-sized
 * client with CIUKI_DRM_DESKTOP_TOKEN, render into its private planes
 * through the ported Mesa driver and the pinned Linux verifier, and copy a
 * plane into screen boxes it names (PRESENT_BOXES). The copy runs under this
 * module's lock and completes before the call returns, as a windowed swap:
 * the desktop may draw there with the CPU at once. Round 3: with
 * CIUKI_DRM_PRESENT_ASYNC on the retained ring the copy may stay queued (the
 * reply says so); the desktop then finishes it (a PRESENT_BOXES with no box)
 * before its next CPU present (section 16.9). The game's lease rules
 * are unchanged: a lease suspends the grant (the client is then no longer
 * live and is reaped), and any other client's OPEN closes it first (drm.c). */
static uint32_t desktop_frames, desktop_refused;
static bool desktop_presentable(uint32_t pid)
{
    struct process *desktop=proc_find(pid);
    return pid && desktop && desktop->state==PROC_LIVE && desktop->pid==supervisor_desktop_pid() &&
        grants_display_presentable(desktop) && !display_present_active() && fbdev_get()->present;
}
bool display_desktop_drm_live(uint32_t pid, uint32_t token, uint32_t generation)
{
    if (token!=CIUKI_DRM_DESKTOP_TOKEN) return false;
    kmutex_lock(&lock);
    bool live=desktop_presentable(pid) && generation==fbdev_get()->generation;
    kmutex_unlock(&lock);
    return live;
}
/* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN; docs/directives/fx-drmrender.md
 * item 3): a render client's authority. Linux v6.1.100 opens a render node
 * (/dev/dri/renderD128, drm_drv.c DRM_MINOR_RENDER) for any process the
 * node's file permission admits, without a master, lease or drawable; its
 * files are released when the process exits. Here the node's permission is
 * the device authority of the other user devices (com_native.c,
 * media_dev.c): a live process of an interactive session, or a system
 * process. The generation is the render3d service's, checked by drm.c; a
 * full-screen lease, a revoke or a window's end does not change this
 * answer, so the reap closes a render client only when its process is gone
 * or has lost this authority. */
bool display_render_drm_live(uint32_t pid, uint32_t token, uint32_t generation)
{
    (void)generation;
    if (token!=CIUKI_DRM_RENDER_TOKEN || !pid) return false;
    struct process *p=proc_find(pid);
    return p && p->state==PROC_LIVE && (security_device_session(p) || security_device_system(p));
}
int display_desktop_drm_control(void *service, uint32_t pid, struct ciuki_w32_render3d_args *r,
    void *data, uint32_t bytes,
    int (*dispatch)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *))
{
    kmutex_lock(&lock);
    struct fb_device f=*fbdev_get();
    int e=r->token!=CIUKI_DRM_DESKTOP_TOKEN || !desktop_presentable(pid) ? -EACCES :
        r->generation!=f.generation ? -ENODEV : 0;
    /* The client's planes are the screen: a box is at the same place in both. */
    if (!e && r->kind==CIUKI_DRM_OPEN && (r->width!=f.width || r->height!=f.height)) e=-EOPNOTSUPP;
    if (e || r->kind!=CIUKI_DRM_PRESENT_BOXES) {
        bool present_kind=r->kind==CIUKI_DRM_PRESENT || r->kind==CIUKI_DRM_PRESENT_PLANE ||
            r->kind==CIUKI_DRM_PRESENT_WINDOW;
        kmutex_unlock(&lock);
        if (e) return e;
        /* Neither a lease presentation nor a window's swap is the desktop's.
         * Nor a READ: the desktop only presents what it drew (fx-anim3d round
         * 2: its heap is zero-filled like every client's; round 3: every page
         * at its first use, savage3d_owner.c mesa_open, lazy_range; the
         * refusal keeps its request set minimal). */
        if (present_kind || r->kind==CIUKI_DRM_READ) return -EACCES;
        return dispatch(service,pid,r,data,bytes,&f);
    }
    const struct ciuki_present_drawable *b=data;
    unsigned copied=0;
    bool queued=false;
    if (!b || bytes!=sizeof(*b) || b->x || b->y || b->width!=f.width || b->height!=f.height ||
        (r->resource!=CIUKI_DRM_FRONT && r->resource!=CIUKI_DRM_BACK) ||
        (r->format&~CIUKI_DRM_PRESENT_ASYNC)) e=-EINVAL;
    else e=ciuki_present_drawable_valid(b,f.width,f.height);
    /* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 1): with
     * CIUKI_DRM_PRESENT_ASYNC the copies may stay queued behind the frame's
     * draw (the retained ring: one frame in flight, as a GL compositor's
     * swap with a fence); no box is the finish: everything the client
     * queued completes and the engine goes back to the 2D owner before the
     * desktop's CPU presents. A synchronous copy gives the engine back too. */
    if (!e) {
        struct render3d_window w={.x=0,.y=0,.count=b->count,
            .flags=!b->count ? R3D_WINDOW_FINISH : (r->format&CIUKI_DRM_PRESENT_ASYNC) ? R3D_WINDOW_ASYNC : R3D_WINDOW_RELEASE};
        for (unsigned i=0;i<b->count;i++) {
            w.box[i].x1=b->boxes[i].x1; w.box[i].y1=b->boxes[i].y1;
            w.box[i].x2=b->boxes[i].x2; w.box[i].y2=b->boxes[i].y2;
        }
        struct ciuki_w32_render3d_args a=*r;
        a.bytes=0;   /* drm_present_window: the boxes are the window's, no payload */
        e=drm_present_window(service,pid,&a,&f,&w);
        if (e>0) { queued=true; e=0; }
        if (!e) copied=b->count;
    }
    if (!e) { r->levels=copied; r->format=queued ? CIUKI_DRM_PRESENT_ASYNC : 0; if (copied) desktop_frames++; }
    else desktop_refused++;
    bool first=!e && copied && desktop_frames==1;
    uint32_t refused=desktop_refused;
    kmutex_unlock(&lock);
    if (first) klog("[display] desktop-3d first-frame pid=%u boxes=%u plane=%s",pid,copied,
        r->resource==CIUKI_DRM_BACK ? "back" : "front");
    /* The first refusal and every 64th (a fault ends the desktop's 3D path). */
    if (e && (refused&63u)==1u) klog("[display] desktop-3d refused pid=%u error=%d count=%u",pid,e,refused);
    return e;
}
/* The desktop's client yielded the device (render3d_transport.c). */
void display_desktop_yield_record(uint32_t pid, const char *why, int error, uint32_t count)
{
    klog("[3d] desktop yield pid=%u reason=%s error=%d count=%u",pid,why,error,count);
}
void display_drawable_process_exit(struct process *p)
{
    if (!p) return;
    kmutex_lock(&lock);
    for (unsigned i=0;i<DRAWABLES;i++)
        if (table[i].live && (table[i].owner==p->pid || table[i].desktop==p->pid))
            drop(&table[i],table[i].owner==p->pid ? "exit" : "desktop-exit");
    kmutex_unlock(&lock);
}
void display_drawable_barrier(void)
{
    kmutex_lock(&lock);
    kmutex_unlock(&lock);
}
