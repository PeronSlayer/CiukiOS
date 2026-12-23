/* SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "drm.h"
#include "../render3d.h"
struct drm_client {
    const struct drm_driver *driver;
    void *private;
    uint32_t pid,token,generation,handle;
    struct ciuki_drm_info info;
    /* fx-r300 c23 (drm.h drm_carry): the generation of the client's OPEN,
     * which every request it sends names, and the backend's lease epoch
     * then (0: none, the client ends at the next generation change). */
    uint32_t origin,epoch;
    /* fx-anim3d: the desktop's own animation client (CIUKI_DRM_DESKTOP_TOKEN):
     * it holds the heap only while a window animation draws and yields to
     * any other client (drm_yield_desktop). */
    bool desktop;
    /* fx-drmrender (drm.h "client table"): a render client, a file on the
     * family's render minor (abi.h CIUKI_DRM_RENDER_TOKEN). Lives in
     * render3d_service drm_render[], never in drm. */
    bool render;
};
/* fx-q3exit (trial upd12o, Quake III timedemo closed by Alt+F4): the
 * display worker's reap (drm_reap, lease no longer live) and the accelerator
 * stop of the lease revoke's mode set (savage3d_owner_stop -> render3d_close,
 * in the desktop's thread) both closed the same client. The driver's close
 * blocks after its idle proof (Savage: the AGP and shadow attempt markers are
 * disk writes), so the second closer re-entered it on a half-closed client:
 * its DRI1 screen was already closed (xddx_dri1_close_screen: -EBUSY), the
 * reap quarantined the service and the stop failed with -EIO. Linux v6.1.100
 * drm_release (drm_file.c) runs a legacy driver's file release and
 * drm_lastclose under drm_global_mutex, and a file is released once: here
 * one closer at a time. The exclusion lives in the service, which outlives
 * the client, and is taken before the client pointer is read, so a refused
 * second closer never touches a client the first one frees.
 *
 * Round 3 (lead decision 2026-11-23 12:14, review finding 2): the same
 * exclusion (render3d_service drm_exclusive, render3d_drm_exclude) covers an
 * OPEN from before its reserve to its publication or rollback, and the
 * service teardown (render3d_close) also with no client open: Linux v6.1
 * drm_open takes drm_global_mutex as drm_release does. A try-lock: the stop
 * holds fbdev's presenter, which an OPEN's reserve takes. */

/* fx-q3exit: a client request (CONTROL, CONTROL_REF, UPLOAD, READ, PRESENT,
 * PRESENT_PLANE, PRESENT_WINDOW), the reap's lease validation and poll, or
 * another reader uses the client. Since fx-q3cpu the caller's thread runs
 * CONTROL/CONTROL_REF under the service reservation, which the accelerator
 * stop does not take: without this count a stop could free the client under
 * a preempted control. Users may overlap each other (the reservation orders
 * them in the kernel), never a close: the count is published before the
 * exclusion is read, and a closer takes the exclusion before it reads the
 * count (sequentially consistent), so one of the two always sees the other.
 * Linux v6.1 holds a file reference across an ioctl (fdget) and releases
 * the file after the last one (fs/file_table.c fput, __fput -> drm_release).
 * false: the exclusion is held (a close, an OPEN or a teardown at work). */
static bool drm_use(struct render3d_service *s) {
    __atomic_add_fetch(&s->drm_users,1,__ATOMIC_SEQ_CST);
    if(!__atomic_load_n(&s->drm_exclusive,__ATOMIC_SEQ_CST)) return true;
    __atomic_sub_fetch(&s->drm_users,1,__ATOMIC_SEQ_CST); return false;
}
static void drm_unuse(struct render3d_service *s) { __atomic_sub_fetch(&s->drm_users,1,__ATOMIC_SEQ_CST); }
/* fx-drmrender (drm.h "client table"). A render client's slot is read like
 * s->drm: under a user reference or the exclusion (or the reservation,
 * which orders the kernel's requests), published and cleared atomically. */
static struct drm_client *render_slot(const struct render3d_service *s,unsigned i)
{
    return __atomic_load_n(&((struct render3d_service *)s)->drm_render[i],__ATOMIC_SEQ_CST);
}
unsigned drm_render_count(const struct render3d_service *s)
{
    unsigned n=0;
    for(unsigned i=0;s && i<CIUKI_DRM_RENDER_CLIENTS;i++) n+=render_slot(s,i)!=0;
    return n;
}
bool drm_clients_open(const struct render3d_service *s)
{
    return s && (__atomic_load_n(&((struct render3d_service *)s)->drm,__ATOMIC_SEQ_CST) || drm_render_count(s));
}
/* Linux v6.1.100 drm_file.c: drm_open sets the device up only at its first
 * open (dev->open_count 0 -> 1, drm_legacy_setup) and drm_release runs
 * drm_lastclose only at the last close, whichever minor the files are on.
 * The family's reserve (the module bound, the device taken from its 2D
 * owner, its heap claimed) and unreserve are that first open and last close
 * here, over the primary and the render clients alike. With no render
 * client open both run at every primary OPEN and close, as before. Called
 * with the exclusion held, before a new client is published and after a
 * closed one is unpublished. */
static int device_reserve(struct render3d_service *s)
{
    if(drm_clients_open(s)) return 0;
    return s->backend->reserve ? s->backend->reserve(s->device) : 0;
}
static void device_unreserve(struct render3d_service *s)
{
    if(!drm_clients_open(s) && s->backend->unreserve) s->backend->unreserve(s->device);
}
/* fx-revokebusy (trial upd12t boot 81, Quake III closed by Alt+F4): the
 * reap closed the game's client (its lease no longer live) while the lease
 * revoke's mode change ran in the desktop's thread. The reap's driver close
 * wrote its AGP and shadow attempt ENDs (disk) with the exclusion held, and
 * the revoke's accelerator stop (render3d_close) was refused EBUSY twice
 * ("[3d] stop_failed reason=consumer-close error=-16", "[display]
 * revoke_failed step=accel-stop ... continuation=refused") until the close
 * ended. Linux v6.1 serialises drm_open, drm_release and the device's
 * lastclose (which restores the console mode) under one sleeping
 * drm_global_mutex (drm_file.c); X.Org's SAVAGELeaveVT takes the DRI lock
 * before it restores the console, waiting for the client holding it. Here
 * every client transaction that takes the exclusion (an OPEN, a CLOSE, the
 * reap's close, the desktop yield, drm_close_service) is counted while it
 * holds it, for all services: fbdev's mode change waits for the count to
 * reach zero, bounded, before its admission and without the presenter
 * (fbdev.c change_begin; a closer's idle proof and heap return take the
 * presenter). started numbers the transactions, so a wait that timed out on
 * one is not repeated for it. The service teardown (render3d_close, the
 * stop's own) is not a client transaction and is not counted. */
static uint32_t transactions_live, transactions_started;
static bool transaction_begin(struct render3d_service *s) {
    if(!render3d_drm_exclude(s)) return false;
    __atomic_add_fetch(&transactions_started,1,__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&transactions_live,1,__ATOMIC_SEQ_CST);
    return true;
}
static void transaction_end(struct render3d_service *s) {
    __atomic_sub_fetch(&transactions_live,1,__ATOMIC_SEQ_CST);
    render3d_drm_unexclude(s);
}
uint32_t drm_transactions(uint32_t *started) {
    if(started) *started=__atomic_load_n(&transactions_started,__ATOMIC_SEQ_CST);
    return __atomic_load_n(&transactions_live,__ATOMIC_SEQ_CST);
}
/* fx-revokebusy: fbdev.c, absent in host fixtures without a display. */
#pragma weak fbdev_change_pending
/* The primary client's close with the exclusion held (its CLOSE, the reap,
 * the desktop yield). A user still at work refuses it (EBUSY); a failed
 * driver close keeps the client. fx-drmrender: the render clients stay open
 * (Linux v6.1.100: a file's drm_release touches no other file) and the
 * device stays reserved while one is. */
static int primary_close_excluded(struct render3d_service *s) {
    struct drm_client *c=s->drm;
    if(!c) return 0;
    /* A request, poll or reader still using the client (drm_use): not now. */
    if(__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST)) return -EBUSY;
    int e=c->driver->close(c->private);
    if(!e) {
        __atomic_store_n(&s->drm,NULL,__ATOMIC_SEQ_CST);
        device_unreserve(s);
        s->host.free(s->host.ctx,c);
    }
    return e;
}
/* fx-drmrender: render client i's close with the exclusion held, as the
 * primary's (its CLOSE, the reap once its process is gone, the teardown). */
static int render_close_excluded(struct render3d_service *s,unsigned i) {
    struct drm_client *c=render_slot(s,i);
    if(!c) return 0;
    if(__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST)) return -EBUSY;
    int e=c->driver->close(c->private);
    if(!e) {
        __atomic_store_n(&s->drm_render[i],NULL,__ATOMIC_SEQ_CST);
        device_unreserve(s);
        s->host.free(s->host.ctx,c);
    }
    return e;
}
/* The close with the exclusion held (drm.h drm_close_excluded): the service
 * teardown (render3d_close) and an owner's stop close every client of the
 * device. fx-drmrender: the render clients first, the primary last, so the
 * device is released at the primary's close as before when it is the last;
 * the first refusal stops it and leaves the rest open. */
int drm_close_excluded(struct render3d_service *s) {
    if(!drm_clients_open(s)) return 0;
    if(__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST)) return -EBUSY;
    for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++) {
        int e=render_close_excluded(s,i);
        if(e) return e;
    }
    return primary_close_excluded(s);
}
int drm_close_service(struct render3d_service *s) {
    if(!drm_clients_open(s)) return 0;
    if(!transaction_begin(s)) return -EBUSY;
    int e=drm_close_excluded(s);
    transaction_end(s);
    return e;
}
/* fx-q3exit: a refusal that is not a device failure (a closer already at
 * work, the service busy with a job, an interrupted wait): the reap retries
 * at its next poll, as fbdev retries a transiently refused accelerator stop. */
static bool drm_transient(int e) { return e==-EBUSY || e==-EAGAIN || e==-EINTR; }
/* fx-q3exit round 3: these read the client under a user reference, so a
 * close in another thread never frees it under the read (it is refused
 * EBUSY meanwhile). With the exclusion held (a close, an OPEN, a teardown)
 * there is no client to read: false or 0. */
bool drm_client_owned(struct render3d_service *s,uint32_t pid) {
    if(!drm_use(s)) return false;
    const struct drm_client *c=s->drm; bool owned=c && c->pid==pid;
    drm_unuse(s); return owned;
}
/* For a caller inside a request of the client (a user already): its pid. */
uint32_t drm_client_pid(const struct render3d_service *s) {
    const struct drm_client *c=s->drm; return c ? c->pid : 0;
}
bool drm_client_desktop(struct render3d_service *s) {
    if(!s || !drm_use(s)) return false;
    const struct drm_client *c=s->drm; bool desktop=c && c->desktop;
    drm_unuse(s); return desktop;
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 1, KM10.7.1 "DRM
 * client"): the client a display module's unbind may not close: an
 * application's (a game's lease, a windowed GL client). The desktop's own
 * animation client is not one: it yields to anything (drm_yield_desktop) and
 * the unbind closes it. true also while the lifetime exclusion is held (an
 * OPEN, a CLOSE or a teardown at work: the query answers busy_3d and the
 * request is retried). No side effect. */
bool drm_client_foreign(struct render3d_service *s) {
    if(!s) return false;
    if(!drm_use(s)) return true;
    const struct drm_client *c=s->drm; bool foreign=c && !c->desktop;
    /* fx-drmrender: a render client is always an application's. */
    foreign|=drm_render_count(s)!=0;
    drm_unuse(s); return foreign;
}
/* fx-kmod KM10.7 rule 2: the client's driver table and private state are
 * the module's (drm_open_excluded stores what the backend's drm names and
 * what its open returned). Counts the two when they lie in [lo, hi). The
 * caller keeps the client from being freed under the read (the service
 * reservation, or interrupts off: the client is unpublished before its
 * free, drm_close_excluded). */
static unsigned client_references(const struct drm_client *c,uint32_t lo,uint32_t hi) {
    if(!c) return 0;
    uint32_t d=(uint32_t)(uintptr_t)c->driver,p=(uint32_t)(uintptr_t)c->private;   /* kernel addresses: 32 bit */
    return (unsigned)(d && d>=lo && d<hi)+(unsigned)(p && p>=lo && p<hi);
}
unsigned drm_client_references(const struct render3d_service *s,uint32_t lo,uint32_t hi) {
    if(!s) return 0;
    unsigned n=client_references(s->drm,lo,hi);
    for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++) n+=client_references(render_slot(s,i),lo,hi);   /* fx-drmrender */
    return n;
}
/* fx-anim3d: another process opens the device (a game's lease, a windowed GL
 * client) or a hardware render3d context starts: the desktop's animation
 * client is closed first, as an X server's own 3D use never keeps a DRI
 * client from the hardware lock. Its next request is refused (EACCES: no
 * client) and the desktop shows the rest of its motion on the CPU path.
 * 0: no desktop client is left; otherwise the close's error (an engine that
 * did not prove idle keeps everything, as any refused close).
 * fx-q3exit round 3: with the exclusion held by the caller. */
static struct drm_desktop_yields yields;
static int drm_yield_excluded(struct render3d_service *s,const char *why) {
    struct drm_client *c=s->drm;
    if(!c || !c->desktop) return 0;
    uint32_t pid=c->pid;
    int e=primary_close_excluded(s);
    yields.count++; yields.pid=pid; yields.error=e; yields.why=why;
    return e;
}
int drm_yield_desktop(struct render3d_service *s,const char *why) {
    if(!s || !s->drm) return 0;
    if(!transaction_begin(s)) return -EBUSY;
    int e=drm_yield_excluded(s,why);
    transaction_end(s);
    return e;
}
void drm_desktop_yields(struct drm_desktop_yields *out) { *out=yields; }
/* fx-q3exit round 3: the service still admits a client of this generation.
 * Read before an OPEN takes the exclusion (a cheap refusal) and again under
 * it, before the reserve and before the publication: a device lost meanwhile
 * (another thread's stop, render3d_device_lost) or a closed admission never
 * receives a client. */
/* fx-savagefam: render3d_backend.drm_qualified when the backend has it. */
static bool drm_backend_qualified(const struct render3d_service *s) {
    return s->backend->drm_qualified ? s->backend->drm_qualified(s->device,s->generation) :
        s->backend->qualified(s->device,s->generation);
}
static bool drm_admits(const struct render3d_service *s,const struct ciuki_w32_render3d_args *a) {
    return s->admission && !s->quarantined && a->generation==s->generation && drm_backend_qualified(s);
}
/* fx-q3exit round 3 (review finding 2): the whole OPEN transaction under the
 * exclusion, from before the reserve to the publication or the rollback.
 * The reserve and the driver's open can sleep (the fbdev presenter, the AGP
 * and shadow attempt marker writes of mesa_open) while s->drm is still null;
 * a teardown in another thread is refused EBUSY meanwhile instead of
 * retiring the heap under them. An admission lost during the open rolls the
 * client back (driver close, unreserve, free); a rollback close the driver
 * refuses keeps the client published for the existing close paths (drm.h:
 * a failed close retains it), never usable (the service refuses every
 * request), and the OPEN fails. */
/* fx-legacydrm round 5 (abi.h CIUKI_DRM_INFO_V1_BYTES): QUERY and OPEN take
 * the current record or the one of earlier SDKs (no flags member). */
static bool drm_info_bytes(uint32_t bytes) {
    return bytes==sizeof(struct ciuki_drm_info) || bytes==CIUKI_DRM_INFO_V1_BYTES;
}
/* fx-q3scanout (drm.h). */
bool drm_screen_lease(const struct fb_device *fb,bool lease,bool desktop,uint32_t width,uint32_t height,uint32_t bits,
                      bool frame_x1r5g5b5)
{
    return fb && lease && !desktop && !fb->windowed && width && width==fb->width && height==fb->height &&
        bits==fb->bpp && drm_frame_conversion(fb,frame_x1r5g5b5)==DRM_CONVERT_NONE;
}
static int drm_open_excluded(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                             void *data,uint32_t bytes,const struct fb_device *fb,bool lease) {
    if(!drm_admits(s,a)) return -EACCES;
    bool desktop=a->token==CIUKI_DRM_DESKTOP_TOKEN;
    struct drm_client *c=s->drm;
    if(c && c->desktop && !(desktop && c->pid==pid)) {
        if(drm_yield_excluded(s,"open")) return -EBUSY;
        c=s->drm;
    }
    if(!drm_info_bytes(bytes) || c || s->busy || s->queued) return -EBUSY;
    for(unsigned i=0;i<R3D_CONTEXTS;i++) if(s->contexts[i].live && s->contexts[i].hardware) return -EBUSY;
    if(!a->width || !a->height || a->width>fb->width || a->height>fb->height) return -EINVAL;
    /* fx-d3d89 round 4 (lead decision 3, drm.h drm_depth_matches): a drawable of another colour depth than the
     * screen (the lease's mode, or the desktop for a window or the desktop's client) is refused here for every
     * family, before the reserve and the driver's open: some families admitted any pair and refused only at
     * present (Rage 128 and Mach64 by quarantining the service). A request without a format (0: the family
     * answers its own) is checked on the reply below. */
    if(a->format && !drm_depth_matches(fb,a->format)) return -EOPNOTSUPP;
    if(s->next_handle==UINT32_MAX) return -ENOSPC;
    c=s->host.alloc(s->host.ctx,sizeof(*c)); if(!c) return -ENOMEM;
    memset(c,0,sizeof(*c)); c->driver=s->backend->drm;
    /* fx-anim3d round 5 (abi.h): the desktop's client names the
     * off-screen rows its 2D cache keeps; the reserve claims the rest. */
    s->media_open=a->resource==CIUKI_DRM_IOCTL_XVMC && !a->levels;
    s->keep_rows=desktop && !s->media_open ? a->resource : 0;
    s->window_open=!lease && !desktop;   /* fx-gpuhist round 19: a window drawable's client */
    /* fx-legacydrm round 5 (abi.h CIUKI_DRM_INFO_PAGE_FLIP): only an OPEN
     * of the present lease whose client is the leased mode, in its format,
     * that can receive the flag, may be laid out for the module's flip. */
    s->flip_lease=lease && !desktop && bytes==sizeof(struct ciuki_drm_info) && !fb->windowed &&
        a->width==fb->width && a->height==fb->height && a->format==fb->bpp;
    /* fx-q3scanout (drm.h "exclusive full-screen front buffer"): the client
     * of the present lease at the leased mode, in its format and layout: the
     * family may make the scanout its front buffer. */
    s->screen_lease=drm_screen_lease(fb,lease,desktop,a->width,a->height,a->format,s->backend->drm_window_x1r5g5b5);
    /* fx-drmrender: the device's first open only (an open render client
     * holds it reserved already). */
    int e=device_reserve(s);
    if(e) { s->keep_rows=0; s->flip_lease=s->screen_lease=false; s->window_open=s->media_open=false; s->host.free(s->host.ctx,c); return e; }
    e=c->driver->open(s,a,&c->info,&c->private);
    if(!s->flip_lease) c->info.flags&=~CIUKI_DRM_INFO_PAGE_FLIP;
    /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): the family's
     * driver reports the capability; a table without present_plane (the
     * request would answer EOPNOTSUPP) never claims it. */
    if(!c->driver->present_plane) c->info.flags&=~CIUKI_DRM_INFO_PRESENT_PLANE;
    s->keep_rows=0; s->flip_lease=s->screen_lease=false; s->window_open=s->media_open=false;
    if(e) { device_unreserve(s); s->host.free(s->host.ctx,c); return e; }
    c->pid=pid; c->token=a->token; c->generation=a->generation; c->desktop=desktop;
    c->origin=a->generation;
    c->epoch=!desktop && s->backend->lease_epoch ? s->backend->lease_epoch(s->device) : 0;
    c->handle=++s->next_handle;
    /* fx-d3d89 round 4: an OPEN without a format gets the drawable the family laid out, which must be at the
     * screen's depth too (a reply that names its colour bits); refused as the admission's loss is rolled back,
     * with -EOPNOTSUPP. */
    bool admitted=drm_admits(s,a);
    if(!admitted || (!a->format && c->info.color_bits && !drm_depth_matches(fb,c->info.color_bits))) {
        int closed=c->driver->close(c->private);
        if(!closed) {
            device_unreserve(s);
            s->host.free(s->host.ctx,c);
        } else __atomic_store_n(&s->drm,c,__ATOMIC_SEQ_CST);
        return admitted ? -EOPNOTSUPP : -EACCES;
    }
    __atomic_store_n(&s->drm,c,__ATOMIC_SEQ_CST); a->context=c->handle;
    memcpy(data,&c->info,bytes); return 0;
}
static int drm_client_request(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,
                              void *,uint32_t,const struct fb_device *);
static int client_request(struct render3d_service *,struct drm_client *,struct ciuki_w32_render3d_args *,
                          void *,uint32_t,const struct fb_device *);
/* fx-drmrender: the caller's render client (pid, token, handle) at the
 * generation the request names (its OPEN's, or the current one after a
 * carry, drm_carry); -1 without one. Under a user reference or the
 * exclusion. */
static int render_find(const struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a) {
    for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++) {
        const struct drm_client *c=render_slot(s,i);
        if(c && c->pid==pid && c->token==a->token && c->handle==a->context && c->generation==a->generation) return (int)i;
    }
    return -1;
}
/* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN, drm.h open_render): a render
 * client's OPEN with the exclusion held. Linux v6.1.100 drm_file.c
 * drm_open_helper on a DRM_MINOR_RENDER minor: the file never becomes
 * master (drm_is_primary_client is false, so drm_master_open is not
 * called), needs no authentication and holds no lease; drm_open's first
 * open of the device sets it up (device_reserve). It neither displaces nor
 * waits for the primary client (the lease holder, a window drawable's or
 * the desktop's), which keeps its exclusive mode. The family lays the
 * request out as for QUERY (the device's limits); no lease object is
 * named, so front, back, color_pitch and flags are 0. The admission is read
 * again before the publication, as for the primary's OPEN. */
static int render_open_excluded(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                                void *data,uint32_t bytes,const struct fb_device *fb) {
    if(!drm_admits(s,a)) return -EACCES;
    const struct drm_driver *d=s->backend->drm;
    if(!d->open_render) return -EOPNOTSUPP;   /* DRI1 and module families: no render minor */
    if(!drm_info_bytes(bytes) || !data || !a->width || !a->height || a->width>fb->width || a->height>fb->height)
        return -EINVAL;
    if(s->busy || s->queued) return -EBUSY;
    for(unsigned i=0;i<R3D_CONTEXTS;i++) if(s->contexts[i].live && s->contexts[i].hardware) return -EBUSY;
    unsigned slot=0;
    while(slot<CIUKI_DRM_RENDER_CLIENTS && render_slot(s,slot)) slot++;
    if(slot==CIUKI_DRM_RENDER_CLIENTS) return -ENFILE;   /* the device's render file table is full */
    if(s->next_handle==UINT32_MAX) return -ENOSPC;
    struct drm_client *c=s->host.alloc(s->host.ctx,sizeof(*c)); if(!c) return -ENOMEM;
    memset(c,0,sizeof(*c)); c->driver=d; c->render=true;
    int e=device_reserve(s);
    if(e) { s->host.free(s->host.ctx,c); return e; }
    e=d->open_render(s,a,&c->info,&c->private);
    if(e) { device_unreserve(s); s->host.free(s->host.ctx,c); return e; }
    c->info.front=c->info.back=c->info.color_pitch=c->info.flags=0;
    c->pid=pid; c->token=a->token; c->generation=c->origin=a->generation;
    c->epoch=s->backend->lease_epoch ? s->backend->lease_epoch(s->device) : 0;
    c->handle=++s->next_handle;
    if(!drm_admits(s,a)) {
        int closed=d->close(c->private);
        if(!closed) { device_unreserve(s); s->host.free(s->host.ctx,c); }
        else __atomic_store_n(&s->drm_render[slot],c,__ATOMIC_SEQ_CST);   /* kept for the close paths, never usable */
        return -EACCES;
    }
    __atomic_store_n(&s->drm_render[slot],c,__ATOMIC_SEQ_CST); a->context=c->handle;
    memcpy(data,&c->info,bytes); return 0;
}
/* fx-drmrender: a render client's request. OPEN and CLOSE hold the lifetime
 * exclusion for their transaction, as the primary's. CONTROL and
 * CONTROL_REF go to the family's driver under a user reference, where the
 * family's upstream permission applies (drm_ioctl_permit). Every other kind
 * belongs to the lease holder: EACCES. Linux runs a render file's ioctls
 * without drm_global_mutex, beside another file's open or release; here a
 * request meeting another client's transaction is refused transiently with
 * EAGAIN, which libdrm's drmIoctl restarts (bounded, sdk/gallium/libdrm.c). */
static int render_dispatch(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                           void *data,uint32_t bytes,const struct fb_device *fb) {
    if(a->kind==CIUKI_DRM_OPEN || a->kind==CIUKI_DRM_CLOSE) {
        if(!transaction_begin(s)) return -EBUSY;
        int e;
        if(a->kind==CIUKI_DRM_OPEN) e=render_open_excluded(s,pid,a,data,bytes,fb);
        else {
            int i=render_find(s,pid,a);
            e=i<0 ? -EACCES : bytes ? -EINVAL : render_close_excluded(s,(unsigned)i);
        }
        transaction_end(s);
        return e;
    }
    if(a->kind!=CIUKI_DRM_CONTROL && a->kind!=CIUKI_DRM_CONTROL_REF) return -EACCES;
    /* Only a teardown holds the exclusion outside the service reservation:
     * answer as the primary does (fx-drmrender review r1, finding 5). */
    if(!drm_use(s)) return -EACCES;
    int i=render_find(s,pid,a);
    int e=i<0 ? -EACCES : client_request(s,render_slot(s,(unsigned)i),a,data,bytes,fb);
    drm_unuse(s);
    return e;
}
static int service_pause_error(const struct render3d_service *s)
{
    if (s && s->recovery_pending) return s->recovery_failed && !s->recovery_attempting ? -EIO : -EAGAIN;
    if (s && s->drm_paused && !s->quarantined) return -EAGAIN;
    return 0;
}
static int dispatch(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                    void *data,uint32_t bytes,const struct fb_device *fb,bool lease_verified,bool lease) {
    /* A completed failed attempt admits CPU-only destruction without a
     * live framebuffer, lease or backend certificate. File identity and
     * lifetime exclusion still apply, including render-node files. */
    if (s && s->recovery_pending && s->recovery_failed && !s->recovery_attempting && a->kind==CIUKI_DRM_CLOSE) {
        if (!pid || !a->token || a->generation!=s->generation) return -EACCES;
        if (bytes || a->bytes) return -EINVAL;
        if (a->token==CIUKI_DRM_RENDER_TOKEN) return render_dispatch(s,pid,a,data,bytes,fb);
        if (!transaction_begin(s)) return -EBUSY;
        struct drm_client *c=s->drm;
        int e=!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context ? -EACCES :
            primary_close_excluded(s);
        transaction_end(s);return e;
    }
    int paused=service_pause_error(s);
    if (paused) return paused;
    /* QUERY is metadata only. The nominated owner's QUERY branch plans a
     * layout without opening a client or reserving/clearing its heap. It is
     * valid while another process owns the display and grants no authority. */
    if(a->kind==CIUKI_DRM_QUERY) {
        if(!fb || !pid || !s || !s->backend || !s->backend->drm ||
            !s->admission || s->quarantined || s->busy ||
            fb->generation!=s->generation ||
            !drm_backend_qualified(s)) return -EACCES;
        if(!drm_info_bytes(bytes) || bytes!=a->bytes || !data ||
            a->context || (a->generation && a->generation!=s->generation) || !a->width || !a->height ||
            a->width>fb->width || a->height>fb->height) return -EINVAL;
        /* fx-q3exit: no layout is planned while a client's close is tearing
         * its heap down, an OPEN reserves it or the service is torn down
         * (another thread); the caller asks again. */
        if(__atomic_load_n(&s->drm_exclusive,__ATOMIC_ACQUIRE)) return -EBUSY;
        /* fx-anim3d: the desktop asks before a window animation; it never
         * displaces a client (OPEN would yield to one, not take from it). */
        if(a->token==CIUKI_DRM_DESKTOP_TOKEN) {
            if(s->drm) return -EBUSY;
            for(unsigned i=0;i<R3D_CONTEXTS;i++) if(s->contexts[i].live && s->contexts[i].hardware) return -EBUSY;
        }
        struct ciuki_drm_info info={0};
        void *private=NULL;
        int e=s->backend->drm->open(s,a,&info,&private);
        if(e) return e;
        if(private) { s->backend->drm->close(private); return -EIO; }
        /* fx-legacydrm round 5: a QUERY plans no flip (s->flip_lease is false).
         * fx-d3d89 round 3: the family's PRESENT_PLANE capability stays, and
         * only where the driver serves the request (abi.h). */
        info.flags&=s->backend->drm->present_plane ? CIUKI_DRM_INFO_PRESENT_PLANE : 0u;
        memcpy(data,&info,bytes);return 0;
    }
    if(!fb || !lease_verified || !pid || !a->token || !s || !s->backend || !s->backend->drm ||
        a->generation!=s->generation || !s->admission || s->quarantined ||
        !drm_backend_qualified(s)) return -EACCES;
    if(bytes!=a->bytes || (bytes && !data)) return -EINVAL;
    if(a->token==CIUKI_DRM_RENDER_TOKEN) return render_dispatch(s,pid,a,data,bytes,fb);   /* fx-drmrender */
    /* fx-q3exit: the client is being closed by another thread (drm_reap or
     * an accelerator stop): no request reaches its half-closed private
     * state. A client request gets EACCES, as after a lease revoke (Mesa's
     * device marks itself lost, sdk/mesa/device.c exchange); an OPEN or a
     * second CLOSE is refused transiently. */
    if(a->kind!=CIUKI_DRM_OPEN && a->kind!=CIUKI_DRM_CLOSE) {
        /* A client request is a user while it runs (drm_use): an accelerator
         * stop closing meanwhile is refused EBUSY instead of freeing the
         * client under a preempted control. Counted before the client is
         * read, so a close that completed first leaves no client to use. */
        if(!drm_use(s)) return -EACCES;
        int e=drm_client_request(s,pid,a,data,bytes,fb);
        drm_unuse(s);
        return e;
    }
    /* fx-q3exit round 3: OPEN and CLOSE hold the exclusion for their whole
     * transaction; another holder (a close, an OPEN, a teardown) refuses
     * them transiently. The client is read only under it. */
    if(!transaction_begin(s)) return -EBUSY;
    int e;
    if(a->kind==CIUKI_DRM_OPEN) e=drm_open_excluded(s,pid,a,data,bytes,fb,lease);
    else {   /* CIUKI_DRM_CLOSE */
        struct drm_client *c=s->drm;
        e=!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context ? -EACCES :
            bytes ? -EINVAL : primary_close_excluded(s);
    }
    transaction_end(s);
    return e;
}
int drm_dispatch(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                 void *data,uint32_t bytes,const struct fb_device *fb,bool lease_verified) {
    return dispatch(s,pid,a,data,bytes,fb,lease_verified,false);
}
/* fx-legacydrm round 5: the present lease's own dispatch (drm.h). */
int drm_dispatch_lease(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                       void *data,uint32_t bytes,const struct fb_device *fb) {
    return dispatch(s,pid,a,data,bytes,fb,true,true);
}
/* fx-gpuhist round 26: the desktop's own client renders the screen's layout (round 25 never converted it); since the
 * conversion is the family's copy (drm_frame_conversion on the fb it is given), that client's copies get the screen
 * described in the family's own 16-bit layout, so no family converts its frames. Every other client gets fb as is. */
static const struct fb_device *drm_client_fb(const struct render3d_service *s,const struct drm_client *c,
                                             const struct fb_device *fb,struct fb_device *tmp)
{
    if(!c->desktop || !fb || !s->backend || drm_frame_conversion(fb,s->backend->drm_window_x1r5g5b5)==DRM_CONVERT_NONE)
        return fb;
    *tmp=*fb;
    if(s->backend->drm_window_x1r5g5b5) { tmp->red_size=5; tmp->red_pos=10; tmp->green_size=5; }
    else { tmp->red_size=5; tmp->red_pos=11; tmp->green_size=6; }
    tmp->green_pos=5; tmp->blue_size=5; tmp->blue_pos=0;
    return tmp;
}
/* fx-q3exit: a request on the caller's client, under a user reference. */
static int drm_client_request(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                              void *data,uint32_t bytes,const struct fb_device *fb) {
    struct drm_client *c=s->drm;
    if(!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context) return -EACCES;
    return client_request(s,c,a,data,bytes,fb);
}
static int client_request(struct render3d_service *s,struct drm_client *c,struct ciuki_w32_render3d_args *a,
                          void *data,uint32_t bytes,const struct fb_device *fb) {
    switch(a->kind) {
    case CIUKI_DRM_CONTROL: return c->driver->control(c->private,a,data,bytes);
    /* fx-q3cpu round 3: data is the transport's drm_control_ref, never the
     * caller's bytes; the record it holds is valid when bytes is its size.
     * fx-q3cpu round 5: Savage's ciuki_drm_cmdbuf_ref or, for the other
     * ports, a ciuki_drm_ioctl_ref whose argument the transport copied. */
    case CIUKI_DRM_CONTROL_REF: {
        const struct drm_control_ref *r=data;
        if(bytes && bytes!=sizeof(struct ciuki_drm_cmdbuf_ref) && bytes!=sizeof(struct ciuki_drm_ioctl_ref)) return -EINVAL;
        if(!r || !r->user || r->record_bytes!=bytes) return -EINVAL;
        if(bytes==sizeof(struct ciuki_drm_ioctl_ref) &&
           (r->argument_bytes!=r->ioctl.argument_bytes || (r->argument_bytes && !r->argument))) return -EINVAL;
        return c->driver->control_ref ? c->driver->control_ref(c->private,a,data) : -EOPNOTSUPP;
    }
    case CIUKI_DRM_UPLOAD: case CIUKI_DRM_READ:
        return c->driver->transfer(c->private,a->format,a->resource,data,bytes,a->kind==CIUKI_DRM_UPLOAD);
    case CIUKI_DRM_PRESENT: {
        if(bytes) return -EINVAL;
        /* fx-gpuhist round 26 (lead decision 2): a frame of the other 16-bit layout is converted inside the family's
         * own copy (drm_convert_copy), never afterwards on the screen. */
        struct fb_device tmp;
        return c->driver->present(c->private,drm_client_fb(s,c,fb,&tmp));
    }
    /* fx-r300 c24 (abi.h CIUKI_DRM_BUFFERS): DRI2GetBuffers again. The
     * client keeps its file, handle and generation; its layout is the new
     * one (drm_dispatch's earlier SDK record gets the leading members). */
    case CIUKI_DRM_BUFFERS: {
        if(!drm_info_bytes(bytes) || !data || !a->width || !a->height || a->width>fb->width || a->height>fb->height)
            return -EINVAL;
        if(!c->driver->buffers) return -EOPNOTSUPP;
        struct ciuki_drm_info info={0};
        int e=c->driver->buffers(c->private,a,&info);
        if(e) return e;
        /* no flip the OPEN was not laid out for; fx-d3d89 round 3: the
         * PRESENT_PLANE capability is the OPEN's (the family's, not the layout's) */
        info.flags=(info.flags&c->info.flags&~CIUKI_DRM_INFO_PRESENT_PLANE)|(c->info.flags&CIUKI_DRM_INFO_PRESENT_PLANE);
        c->info=info;
        memcpy(data,&info,bytes);
        return 0;
    }
    case CIUKI_DRM_PRESENT_PLANE: {
        if(bytes || (a->resource!=CIUKI_DRM_FRONT && a->resource!=CIUKI_DRM_BACK)) return -EINVAL;
        struct fb_device tmp;
        return c->driver->present_plane ? c->driver->present_plane(c->private,drm_client_fb(s,c,fb,&tmp),a->resource) :
            -EOPNOTSUPP;
    }
    default: return -EINVAL;
    }
}

/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK is DRM_UNLOCKED in Linux v6.1.100
 * (drm_ioctl.c drm_ioctls[]: DRM_IOCTL_DEF(DRM_IOCTL_WAIT_VBLANK,
 * drm_wait_vblank_ioctl, DRM_UNLOCKED)): it sleeps up to a refresh, or 3 s,
 * holding only the file reference. Here the user reference (drm_use) is that
 * file reference: it keeps the client, the family's device and the service
 * (render3d_close refuses EBUSY) while the caller has released the
 * reservation. */
int drm_wait_vblank(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,
                    struct ciuki_drm_wait_vblank *w,void (*unlocked)(void *),void *ctx)
{
    int paused=service_pause_error(s);
    if (paused) { if (unlocked) unlocked(ctx); return paused; }
    int e=0;
    bool used=false;
    const struct drm_driver *d=0;
    void *private=0;
    if(!s || !a || !w || !pid || !a->token || a->token==CIUKI_DRM_DESKTOP_TOKEN || !s->backend || !s->backend->drm ||
       a->generation!=s->generation || !s->admission || s->quarantined ||
       !s->backend->qualified(s->device,s->generation)) e=-EACCES;
    else if(!(used=drm_use(s))) e=-EACCES;
    else {
        const struct drm_client *c=s->drm;
        if(!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context ||
           c->desktop) e=-EACCES;
        else { d=c->driver; private=c->private; }
    }
    if(unlocked) unlocked(ctx);
    if(!e) e=d->wait_vblank ? d->wait_vblank(private,w) : -EOPNOTSUPP;
    if(used) drm_unuse(s);
    return e;
}

/* fx-legacydrm round 5: CIUKI_DRM_AGES (drm.h). The caller holds the
 * service reservation for the whole call: the driver's ages is a register or
 * writeback read, never a wait. */
int drm_ages(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_ages *g)
{
    int paused=service_pause_error(s);
    if (paused) return paused;
    if(!g) return -EINVAL;
    *g=(struct ciuki_drm_ages){0};
    if(!s || !a || !pid || !a->token || a->token==CIUKI_DRM_DESKTOP_TOKEN || !s->backend || !s->backend->drm ||
       a->generation!=s->generation || !s->admission || s->quarantined ||
       !s->backend->qualified(s->device,s->generation)) return -EACCES;
    const struct drm_client *c=s->drm;
    if(!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context ||
       c->desktop) return -EACCES;
    if(!c->driver->ages) return -EOPNOTSUPP;
    int e=c->driver->ages(c->private,g);
    if(e || g->count>CIUKI_DRM_AGES_MAX) { *g=(struct ciuki_drm_ages){0}; return e?e:-EIO; }
    return 0;
}

/* fx-q3cpu round 5: Linux v6.1.100 drm_ioctl copies out_size bytes of
 * kdata back after drm_ioctl_kernel, whatever the handler returned (also
 * after its permission refusal); out_size comes from the driver's ioctl
 * table, never from the handler. Here the table is the driver's
 * control_out, consulted under the service reservation. */
uint32_t drm_control_out(const struct render3d_service *s,uint32_t command,const void *record,uint32_t bytes)
{
    const struct drm_driver *d=s && s->backend ? s->backend->drm : 0;
    uint32_t n=d && d->control_out && record && bytes ? d->control_out(command,record,bytes) : 0;
    return n<bytes ? n : bytes;
}

/* fx-chromerec Part 7 (review r4 finding 1; drm.h drm_holder_unlock).
 * Linux v6.1.100 drivers/gpu/drm/drm_ioctl.c registers
 * DRM_IOCTL_DEF(DRM_IOCTL_UNLOCK, drm_legacy_unlock, DRM_AUTH), and
 * drm_lock.c drm_legacy_unlock frees the lock through drm_legacy_lock_free
 * whatever the device is doing. Every waiter publishes _DRM_LOCK_CONT
 * (drm_lock_take), so the holder's libdrm DRM_UNLOCK fast CAS fails and its
 * release depends on this kernel UNLOCK: a lease, pause, recovery or
 * generation gate that refused it would strand the lock. The file is found
 * by identity only; the family checks the context is the lock's holder. */
static struct drm_client *holder_find(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a)
{
    for(unsigned i=0;i<=CIUKI_DRM_RENDER_CLIENTS;i++) {
        struct drm_client *c=i<CIUKI_DRM_RENDER_CLIENTS ? render_slot(s,i) : s->drm;
        if(c && c->pid==pid && c->token==a->token && c->handle==a->context &&
           (a->generation==c->origin || a->generation==c->generation)) return c;
    }
    return 0;
}
int drm_holder_unlock(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{
    const struct drm_driver *d=s && s->backend ? s->backend->drm : 0;
    if(!a || !d || !d->unlock || !d->unlock_command || a->resource!=d->unlock_command ||
       (a->kind!=CIUKI_DRM_CONTROL && a->kind!=CIUKI_DRM_CONTROL_REF)) return DRM_HOLDER_UNLOCK_NONE;
    const void *record=data;
    uint32_t n=bytes;
    if(a->kind==CIUKI_DRM_CONTROL_REF) {
        /* The transport's copy: a ciuki_drm_ioctl_ref naming the argument only. */
        const struct drm_control_ref *r=data;
        if(bytes!=sizeof(struct ciuki_drm_ioctl_ref) || !r || r->record_bytes!=bytes || r->ioctl.data_bytes ||
           r->ioctl.data_address || r->argument_bytes!=r->ioctl.argument_bytes || !r->argument) return -EINVAL;
        record=r->argument; n=r->argument_bytes;
    }
    if(a->format || (a->kind==CIUKI_DRM_CONTROL && n!=a->bytes)) return -EINVAL;
    if(!pid || !a->token) return -EACCES;
    if(!record || !n) return -EINVAL;
    if(!drm_use(s)) return -EBUSY;
    struct drm_client *c=holder_find(s,pid,a);
    int e=!c ? -EACCES : c->driver!=d ? -EINVAL : d->unlock(c->private,record,n);
    drm_unuse(s);
    return e;
}

int drm_present_window(struct render3d_service *s,uint32_t pid,struct ciuki_w32_render3d_args *a,
                       const struct fb_device *fb,const struct render3d_window *w)
{
    int paused=service_pause_error(s);
    if (paused) return paused;
    if(!fb || !w || !pid || !a->token || !s || !s->backend || !s->backend->drm ||
        a->generation!=s->generation || !s->admission || s->quarantined ||
        !drm_backend_qualified(s)) return -EACCES;
    /* fx-q3exit, as drm_dispatch's client requests: a user of the client. */
    if(!drm_use(s)) return -EACCES;
    struct drm_client *c=s->drm;
    struct fb_device tmp;
    int e=!c || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context ? -EACCES :
        a->bytes || (a->resource!=CIUKI_DRM_FRONT && a->resource!=CIUKI_DRM_BACK) ? -EINVAL :
        c->driver->present_window ? c->driver->present_window(c->private,drm_client_fb(s,c,fb,&tmp),a->resource,w) : -EOPNOTSUPP;
    /* fx-gpuhist round 26 (lead decision 2): the family's copy converts the window's frame (drm_convert_copy). */
    drm_unuse(s);
    return e;
}
int drm_window_boxes_check(const struct render3d_window *w,const struct fb_device *fb,uint32_t width,uint32_t height)
{
    if(!w || !fb || w->count>R3D_WINDOW_BOXES) return -EINVAL;
    for(unsigned i=0;i<w->count;i++) {
        int64_t x1=w->box[i].x1, y1=w->box[i].y1, x2=w->box[i].x2, y2=w->box[i].y2;
        if(x1<0 || y1<0 || x1>=x2 || y1>=y2 || x2>(int64_t)fb->width || y2>(int64_t)fb->height ||
           x1<(int64_t)w->x || y1<(int64_t)w->y || x2-(int64_t)w->x>(int64_t)width || y2-(int64_t)w->y>(int64_t)height)
            return -EINVAL;
    }
    return 0;
}
unsigned drm_window_rects(const struct render3d_window *w,uint32_t (*rect)[6])
{
    for(unsigned i=0;i<w->count;i++) {
        uint32_t x=(uint32_t)w->box[i].x1, y=(uint32_t)w->box[i].y1;
        rect[i][0]=x-(uint32_t)w->x; rect[i][1]=y-(uint32_t)w->y; rect[i][2]=x; rect[i][3]=y;
        rect[i][4]=(uint32_t)(w->box[i].x2-w->box[i].x1); rect[i][5]=(uint32_t)(w->box[i].y2-w->box[i].y1);
    }
    return w->count;
}
/* fx-gpuhist round 25 (lead decision 5), replacing round 24's refusal of a 16-bit client whose layout is not the
 * desktop's. Upstream: the X server never copies raw pixels between differing formats; a copy whose source and
 * destination formats differ is XRender's Composite (xorg-server fb/fbpict.c fbComposite, as vendored in
 * third_party/xf86-video-intel-2.21.15/upstream/src/sna/fb/fbpict.c: pixman_image_composite with PIXMAN_OP_SRC), and
 * pixman converts through its generic accessors: pixman 0.42.2 pixman/pixman-access.c convert_pixel and
 * convert_channel (lines 240-330), per channel unorm_to_unorm of pixman-private.h (line 1004): a channel
 * with more bits is truncated (val >> (from_bits - to_bits)), one with fewer is expanded by replicating its high
 * bits into the low ones; the x1 padding bit of x1r5g5b5 is not read and is written 0.
 *   r5g6b5 -> x1r5g5b5: red, blue unchanged, green 6 -> 5 bits keeps its top five (g >> 1)
 *   x1r5g5b5 -> r5g6b5: red, blue unchanged, green 5 -> 6 bits is (g << 1) | (g >> 4)
 * (all 65536 values were compared with pixman_image_composite32 of pixman 0.46.4 in both directions, 0 mismatches;
 * docs/validation/fx-gpuhist-r25-16bit-convert.md). Round 26 (lead decision 2): as pixman fetches the source and
 * stores the destination in one pass, the conversion is the family's copy itself (drm_convert_copy, called by the
 * family's present instead of its engine copy when the layouts differ): no unconverted frame reaches the screen and the
 * screen is never read back. */
uint16_t drm_pixel_0565_to_1555(uint16_t p) { return (uint16_t)(((p>>1)&0x7fe0u)|(p&0x1fu)); }
uint16_t drm_pixel_1555_to_0565(uint16_t p) { return (uint16_t)(((p&0x7fe0u)<<1)|((p>>4)&0x20u)|(p&0x1fu)); }
/* fx-d3d89 round 4 (drm.h). */
bool drm_depth_matches(const struct fb_device *fb,uint32_t bits)
{
    return fb && (bits==16 || bits==32) && bits==(fb->bpp==15 ? 16u : fb->bpp);
}
/* fx-gpuhist round 26 (lead decision 2): which way a frame of the family's 16-bit layout converts to the screen's. */
unsigned drm_frame_conversion(const struct fb_device *fb,bool frame_x1r5g5b5)
{
    if(!fb || (fb->bpp!=16 && fb->bpp!=15) || (fb->green_size!=5 && fb->green_size!=6)) return DRM_CONVERT_NONE;
    bool desktop_x1r5g5b5=fb->green_size==5;
    if(desktop_x1r5g5b5==frame_x1r5g5b5) return DRM_CONVERT_NONE;
    return desktop_x1r5g5b5 ? DRM_CONVERT_0565_TO_1555 : DRM_CONVERT_1555_TO_0565;
}
unsigned drm_present_conversion(const struct render3d_service *s,const struct fb_device *fb)
{
    if(!s || !s->backend || !s->backend->drm) return DRM_CONVERT_NONE;
    return drm_frame_conversion(fb,s->backend->drm_window_x1r5g5b5);
}
static inline uint32_t drm_convert_pair(uint32_t v,unsigned mode)
{
    return mode==DRM_CONVERT_0565_TO_1555 ? ((v>>1)&0x7fe07fe0u)|(v&0x001f001fu) :
        ((v&0x7fe07fe0u)<<1)|((v>>4)&0x00200020u)|(v&0x001f001fu);
}
static inline uint16_t drm_convert_one(uint16_t v,unsigned mode)
{
    return mode==DRM_CONVERT_0565_TO_1555 ? drm_pixel_0565_to_1555(v) : drm_pixel_1555_to_0565(v);
}
/* One row: the source is read once, the screen only written (the scanout is write-combined or uncached video
 * memory: a read back of it is the slow access this replaces). Stores are two pixels wide where the screen row allows. */
static void drm_convert_row(volatile uint16_t *d,const volatile uint16_t *s,unsigned n,unsigned mode)
{
    if(((uintptr_t)d&2u) && n) { *d++=drm_convert_one(*s++,mode); n--; }
    volatile uint32_t *q=(volatile uint32_t *)(void *)d;
    if(!((uintptr_t)s&2u)) {
        const volatile uint32_t *r=(const volatile uint32_t *)(const volatile void *)s;
        for(;n>=2;n-=2) *q++=drm_convert_pair(*r++,mode);
        s=(const volatile uint16_t *)(const volatile void *)r;
    } else
        for(;n>=2;n-=2,s+=2) *q++=drm_convert_pair((uint32_t)s[0]|((uint32_t)s[1]<<16),mode);
    if(n) *(volatile uint16_t *)(void *)q=drm_convert_one(*s,mode);
}
int drm_convert_copy(const struct fb_device *fb,const volatile void *plane,uint32_t plane_pitch,uint64_t plane_bytes,
                     const uint32_t (*rect)[6],unsigned count,unsigned mode)
{
    if(mode!=DRM_CONVERT_0565_TO_1555 && mode!=DRM_CONVERT_1555_TO_0565) return -EINVAL;
    if(!fb || !fb->mapped || fb->windowed || (fb->bpp!=16 && fb->bpp!=15) || fb->pitch<fb->width*2u ||
       (fb->size && (uint64_t)fb->pitch*fb->height>fb->size)) return -EOPNOTSUPP;
    if(!plane || !rect || count>R3D_WINDOW_BOXES || (plane_pitch&1u) || ((uintptr_t)plane&1u)) return -EINVAL;
    /* every rectangle is checked before any pixel is written */
    for(unsigned i=0;i<count;i++) {
        uint64_t sx=rect[i][0], sy=rect[i][1], dx=rect[i][2], dy=rect[i][3], w=rect[i][4], h=rect[i][5];
        if(!w || !h || dx+w>fb->width || dy+h>fb->height || sx+w>plane_pitch/2u ||
           (sy+h-1)*plane_pitch+(sx+w)*2u>plane_bytes) return -EINVAL;
    }
    for(unsigned i=0;i<count;i++)
        for(uint32_t j=0;j<rect[i][5];j++)
            drm_convert_row((volatile uint16_t *)(void *)(fb->mapped+(size_t)(rect[i][3]+j)*fb->pitch+(size_t)rect[i][2]*2u),
                (const volatile uint16_t *)(const volatile void *)((const volatile uint8_t *)plane+
                    (size_t)(rect[i][1]+j)*plane_pitch+(size_t)rect[i][0]*2u),rect[i][4],mode);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}
bool drm_window_open_refused(const struct render3d_service *s)
{
    const struct drm_driver *d=s && s->backend ? s->backend->drm : 0;
    return d && !d->present_window;
}
bool drm_window_clip_wanted(const struct render3d_service *s,const struct ciuki_w32_render3d_args *a)
{
    if(!s || !s->backend || !s->backend->drm || !s->backend->drm_window_clip) return false;
    /* A backend whose clip binds only some requests (UniChrome: XvMC) names
     * them, so its other requests keep running without the drawable lock. */
    return !a || !s->backend->drm_window_clip_wanted || s->backend->drm_window_clip_wanted(a);
}
int drm_window_clip(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,
                    const struct render3d_window *w)
{
    int paused=service_pause_error(s);
    if (paused) return paused;
    if(!w || !a || !pid || !a->token || a->token==CIUKI_DRM_DESKTOP_TOKEN || !s || !s->backend || !s->backend->drm ||
        a->generation!=s->generation || !s->admission || s->quarantined || !drm_backend_qualified(s)) return -EACCES;
    if(!drm_use(s)) return -EACCES;
    struct drm_client *c=s->drm;
    int e=!c || c->desktop || c->pid!=pid || c->token!=a->token || c->generation!=a->generation || c->handle!=a->context ? -EACCES :
        s->backend->drm_window_clip ? s->backend->drm_window_clip(s->device,w) : -EOPNOTSUPP;
    drm_unuse(s);
    return e;
}
/* fx-q3exit round 3 (lead decision 2026-11-23 12:14, review finding 1):
 * the reap holds a user reference from before it reads the client through
 * the lease validation (which can sleep: display_present_drm_live takes the
 * lease mutex) and the poll, so a close in another thread meanwhile (the
 * accelerator stop's) is refused EBUSY and never frees the client under it;
 * before, the client was read, validated without a reference and polled
 * after another thread could have freed it. A dead lease releases the
 * reference first (holding it would refuse its own close, EBUSY), then takes
 * the exclusion and closes only the same client: its handle (unique per
 * service), pid, token and generation re-checked under the exclusion. Linux
 * v6.1 releases a file after its last reference (fs/file_table.c fput),
 * under drm_global_mutex (drm_file.c drm_release). A transiently refused
 * close is retried at the next poll; only a close that failed its idle proof
 * quarantines the service. */
/* fx-drmrender: the render clients' reap. A client whose process is gone
 * (lease_live(pid, CIUKI_DRM_RENDER_TOKEN, generation) false: the
 * transport's liveness) is closed as the primary is above; Linux v6.1
 * releases a process's files at its exit (kernel/exit.c do_exit ->
 * exit_files -> fput -> drm_release). The client's identity is copied under
 * a user reference and re-checked under the exclusion; a transient refusal
 * is retried at the next poll, a close that failed its idle proof
 * quarantines the service. */
static void render_reap(struct render3d_service *s,bool (*lease_live)(uint32_t,uint32_t,uint32_t))
{
    if (s->recovery_attempting) return;
    for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++) {
        if(!drm_use(s)) return;
        const struct drm_client *c=render_slot(s,i);
        if(!c) { drm_unuse(s); continue; }
        const uint32_t pid=c->pid,token=c->token,generation=c->generation,handle=c->handle;
        drm_unuse(s);
        if(lease_live(pid,token,generation)) continue;
        if(!transaction_begin(s)) return;
        if(fbdev_change_pending && fbdev_change_pending()) { transaction_end(s); return; }   /* as below */
        c=render_slot(s,i);
        int e=c && c->handle==handle && c->pid==pid && c->token==token ? render_close_excluded(s,i) : 0;
        transaction_end(s);
        if(e && !drm_transient(e)) { s->quarantined=true; s->admission=false; s->close_refused=true; return; }
    }
}
void drm_reap(struct render3d_service *s,bool (*lease_live)(uint32_t,uint32_t,uint32_t))
{
    if (s->recovery_attempting) return;
    render_reap(s,lease_live);   /* fx-drmrender */
    if(!drm_use(s)) return;   /* a close, an OPEN or a teardown at work */
    struct drm_client *c=s->drm;
    if(!c) {
        /* fx-drmrender: with only render clients open the family's polled
         * progress and fault detection run on the first of them. */
        for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS && !c;i++) c=render_slot(s,i);
        int e=c && c->driver->poll ? c->driver->poll(c->private) : 0;
        drm_unuse(s);
        if(e) { s->quarantined=true; s->admission=false; s->faulted=true; }
        return;
    }
    const uint32_t pid=c->pid,token=c->token,generation=c->generation,handle=c->handle;
    if(lease_live(pid,token,generation)) {
        int e=c->driver->poll ? c->driver->poll(c->private) : 0;
        drm_unuse(s);
        if(e) { s->quarantined=true; s->admission=false; s->faulted=true; }   /* the driver saw a fault */
        return;
    }
    drm_unuse(s);
    if(!transaction_begin(s)) return;
    /* fx-revokebusy: a mode change is waiting for the transactions in flight
     * or admitting (fbdev_change_pending): its accelerator stop closes this
     * client itself (render3d_close, the attempt ENDs owed), so the reap
     * leaves it and looks again at its next poll. Read after this close is
     * counted, while fbdev publishes the change before it reads the count
     * (both sequentially consistent): either the change waits for this
     * close or this close is not made. */
    if(fbdev_change_pending && fbdev_change_pending()) { transaction_end(s); return; }
    c=s->drm;
    int e=c && c->handle==handle && c->pid==pid && c->token==token && c->generation==generation ?
        primary_close_excluded(s) : 0;
    transaction_end(s);
    /* fx-q3exit round 2: a refused close, not a device fault (decision 3:
     * re-qualified at the next mode when the stop proves the engine idle). */
    if(e && !drm_transient(e)) { s->quarantined=true; s->admission=false; s->close_refused=true; }
}

/* fx-q3submit (drm.h drm_driver drain). */
bool drm_drains(const struct render3d_service *s)
{
    const struct drm_client *c=s ? s->drm : 0;
    return c && c->driver && c->driver->drain;
}
int drm_drain(struct render3d_service *s)
{
    if(!s || s->drm_paused || !drm_use(s)) return 0;
    struct drm_client *c=s->drm;
    int e=c && c->driver->drain && !s->quarantined ? c->driver->drain(c->private) : 0;
    drm_unuse(s);
    if(e<0) { s->quarantined=true; s->admission=false; s->faulted=true; }   /* the driver saw a fault */
    return e>0;
}

/* fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.37; drm.h). Linux
 * keeps a DRM file open across a VT switch: the X server drops and sets
 * master (xf86-video-ati 6.14.6 RADEONLeaveVT_KMS/EnterVT_KMS), a client's
 * ioctls wait (a frozen process, or EAGAIN repeated by libdrm 2.4.110
 * xf86drm.c drmIoctl), and its file needs no reopen when the server is back.
 * Here a display generation change ended every client (drm_admits, the
 * transport's service_open). A backend that keeps its device's client state
 * across such a change says so with its lease epoch; the client opened under
 * it is carried to the new generation instead of being closed. */
static bool kept_client(const struct render3d_service *s,const struct drm_client *c)
{
    return c && !c->desktop && c->epoch && s->backend && s->backend->lease_epoch &&
        (s->admission || s->drm_paused) &&
        !s->quarantined && s->backend->lease_epoch(s->device)==c->epoch;
}
bool drm_client_kept(struct render3d_service *s)
{
    if(!s || !drm_use(s)) return false;
    bool kept=kept_client(s,s->drm);
    drm_unuse(s); return kept;
}
/* fx-drmrender: the service moves only when every open client (the primary
 * and the render clients) is kept; one client the backend does not keep
 * ends them all with the service, as at any generation change. */
int drm_carry(struct render3d_service *s,uint32_t generation)
{
    if(!s || !generation || !drm_clients_open(s)) return DRM_CARRY_NONE;
    if(!transaction_begin(s)) return -EBUSY;   /* a close, an OPEN or a teardown at work: ask again */
    struct drm_client *c=s->drm;
    int r=DRM_CARRY_NONE;
    bool contexts=false,kept=!c || kept_client(s,c);
    for(unsigned i=0;i<R3D_CONTEXTS;i++) contexts|=s->contexts[i].live;
    for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++) {
        const struct drm_client *r_c=render_slot(s,i);
        if(r_c && !kept_client(s,r_c)) kept=false;
    }
    if(kept && !contexts && !s->busy && !s->queued) {
        bool qualified=s->backend->drm_qualified ? s->backend->drm_qualified(s->device,generation) :
            s->backend->qualified(s->device,generation);
        if(generation==s->generation) r=DRM_CARRY_MOVED;
        else if(!qualified) r=DRM_CARRY_PARKED;
        else {
            s->generation=generation;
            if(c) c->generation=generation;
            for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++) {
                struct drm_client *r_c=render_slot(s,i);
                if(r_c) r_c->generation=generation;
            }
            r=DRM_CARRY_MOVED;
        }
    }
    transaction_end(s);
    return r;
}
static uint32_t kept_generation(const struct render3d_service *s,const struct drm_client *c,uint32_t pid,
                                const struct ciuki_w32_render3d_args *a)
{
    /* A lost file still authenticates its original CLOSE tuple. Render
     * admission/lease-epoch qualification cannot prevent CPU destruction
     * after the retained file moved across a DOS display generation. */
    bool failed_close=a->kind==CIUKI_DRM_CLOSE && s->recovery_pending &&
        s->recovery_failed && !s->recovery_attempting;
    return c && !c->desktop && (failed_close || kept_client(s,c)) &&
        c->pid==pid && c->token==a->token && c->handle==a->context &&
        (a->generation==c->origin || a->generation==c->generation) ? c->generation : 0;
}
uint32_t drm_kept_generation(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a)
{
    if(!s || !a || !pid || !drm_use(s)) return 0;
    uint32_t g=0;
    if(a->token==CIUKI_DRM_RENDER_TOKEN)   /* fx-drmrender: the caller's render client */
        for(unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS && !g;i++) g=kept_generation(s,render_slot(s,i),pid,a);
    else g=kept_generation(s,s->drm,pid,a);
    drm_unuse(s); return g;
}
