/* F5-08: revocable present capability; no framebuffer mapping or BIOS authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/present_abi.h>
#include <ciuki/supervisor.h>
#include <ciuki/win32.h>
#include <ciuki/selftest.h>
#include <ciuki/fbdev.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include "../vm/vga_presenter.h"
#include "lease_perf.h"
extern bool w32_service_desktop_client(struct process *, uint32_t);
extern bool channel_connected(const struct process *, const struct process *);
/* f7-14: a Win32 client holds a desktop service link; a native client holds
 * a channel with the desktop (libdeskui). Both may be granted the lease. */
static bool present_client(struct process *desktop, uint32_t pid)
{
    struct process *p=proc_find(pid);
    if (!p || p->state!=PROC_LIVE || !desktop) return false;
    if (p->personality==PROC_WIN32) return w32_service_desktop_client(desktop,pid);
    return p->personality==PROC_NATIVE && desktop->pid==supervisor_desktop_pid() &&
        desktop->state==PROC_LIVE && channel_connected(desktop,p);
}

/* Lock order: lease -> framebuffer presenter. Mode transactions NEVER hold
 * either mutex across firmware. transfer excludes all new operations there.
 * fx-5 follow-up: the presenter lives in drivers/fbdev.c, so the lease is an
 * outer level rather than an address that only the link order puts below it. */
static struct kmutex lease_lock = KMUTEX_CLASS("display.lease", KMUTEX_LEVEL_OUTER);
static bool active, transfer;
/* Invalid presentation and unfinished desktop restoration are separate states.
 * Keep the tuple across a failed restore; a retry must never become EACCES. */
static bool restore_pending;
static unsigned restore_attempts;
static bool restore_transient(int error)
{
    return error==-ETIMEDOUT || error==-EAGAIN || error==-EINTR || error==-EBUSY;
}
static uint64_t restore_retry_after;
static uint32_t retired_holder;
static uint32_t holder, desktop_pid, token, fb_generation, scale;
static uint16_t saved_mode;
static struct ciuki_present_surface layout;
static uint32_t palette[256];
static struct ciuki_present_gamma gamma;
static uint64_t next_frame;
static bool frame_running;
static bool awaiting_first_frame;
static uint64_t first_frame_deadline;
/* fx-q3vise: the grant's tick, for the first frame's record. On the T23
 * (image 6c3b7800) a Quake III lease was granted and the log ended three
 * seconds later with no trace of whether any frame had reached the panel. */
static uint64_t granted_ticks;
static void first_frame_record(uint32_t pid, uint32_t lease, const char *path)
{
    klog("[display] present_lease=first-frame pid=%u token=%u ms=%llu path=%s",
         pid,lease,(unsigned long long)(g_ticks-granted_ticks),path);
}
/* fx-q3native item 3: one record per lease naming how its first GPU frame
 * reached the screen. blit: an engine copy inside VRAM to the leased scanout
 * (render3d_scanout, or the DRM client's present: Mesa savageSwapBuffers'
 * SAVAGE_CMD_SWAP then the copy to the scanout); copy: the frame was read
 * back from VRAM and written by the CPU, with the reason the direct path was
 * refused. Decided under lease_lock, logged after it. */
static bool method_recorded;
struct method_record { const char *method, *reason; uint32_t pid, token, generation; int error; };
static bool method_take(struct method_record *out, const char *method, const char *reason,
                        uint32_t pid, int error)
{
    if (method_recorded || !active) return false;
    method_recorded=true;
    *out=(struct method_record){method,reason,pid,token,fb_generation,error};
    return true;
}
static void method_log(const struct method_record *m)
{
    klog("[3d] present method=%s reason=%s pid=%u token=%u generation=%u error=%d",
         m->method,m->reason,m->pid,m->token,m->generation,m->error);
}

/* fx-swpresent: the CPU copy present works in bands of whole native rows.
 * acc-quake3 61ad9735 (beta-img10, TCG) measured 290-305 ms per 640x480x32
 * Display call, ~200 ms of it kernel CPU: frame() made 1,440 tiles of 256
 * pixels, each with its own ua_read, lease and presenter hold, per-pixel byte
 * conversion and one volatile byte store per framebuffer byte.
 * A band is at most FBDEV_NATIVE_BAND_BYTES of native rows: one user read per
 * contiguous source run, one table-driven conversion pass (none beyond
 * clearing X for XRGB8888 on x8r8g8b8 with identity gamma, where the source
 * is read straight into the band), then one lease hold spanning one
 * presenter hold and one rep movsd write. Between bands the frame yields
 * with no lock held (R1 of win98-class-resource-management.md).
 * The buffers belong to the frame_running owner: frame() and the
 * render3d CPU copy exclude each other through that flag. */
static uint8_t band_source[FBDEV_NATIVE_BAND_BYTES] __attribute__((aligned(64)));
static uint8_t band_native[FBDEV_NATIVE_BAND_BYTES] __attribute__((aligned(64)));
static struct cvp_surface_lut band_lut;
/* The next copy frame covers the whole surface and its borders whatever its
 * damage: set by a grant and by PALETTE/GAMMA, cleared by a complete frame. */
static bool whole_frame;
struct band_plan {
    struct ciuki_present_surface s;
    cvp_format fmt;
    unsigned n, ox, oy, w, h, x0, y0, x1, y1, band_rows;
    uint32_t stride, bytes, reads, bands;
    struct uaddr *memory;
    uint32_t address;
    const uint8_t *pixels;
};
static cvp_format band_format(const struct fb_device *f)
{
    return (cvp_format){.pitch=f->pitch,.width=(uint16_t)f->width,.height=(uint16_t)f->height,
        .bytes=f->bpp/8,.red_size=f->red_size,.red_pos=f->red_pos,.green_size=f->green_size,
        .green_pos=f->green_pos,.blue_size=f->blue_size,.blue_pos=f->blue_pos};
}
/* damage: source rectangle x,y,w,h, or NULL for the whole native screen. */
static void band_plan_init(struct band_plan *b, const struct ciuki_present_surface *s,
                           const struct fb_device *f, unsigned n, const unsigned *damage)
{
    *b=(struct band_plan){.s=*s,.fmt=band_format(f),.n=n};
    b->w=s->width*n; b->h=s->height*n; b->ox=(f->width-b->w)/2; b->oy=(f->height-b->h)/2;
    if (damage) {
        b->x0=b->ox+damage[0]*n; b->x1=b->ox+(damage[0]+damage[2])*n;
        b->y0=b->oy+damage[1]*n; b->y1=b->oy+(damage[1]+damage[3])*n;
    } else { b->x1=f->width; b->y1=f->height; }
    b->stride=((b->x1-b->x0)*b->fmt.bytes+3u)&~3u;
    /* Native rows per band, and no more source rows than band_source holds:
     * rows <= k*n reads at most k source rows. */
    unsigned k=FBDEV_NATIVE_BAND_BYTES/(s->width*cvp_surface_bytes(s->format));
    b->band_rows=FBDEV_NATIVE_BAND_BYTES/b->stride;
    if (b->band_rows>k*n) b->band_rows=k*n;
}
static int band_read(struct band_plan *b, uint8_t *dst, uint32_t offset, uint32_t bytes)
{
    b->reads++;
    return ua_read(b->memory,dst,b->address+offset,bytes);
}
/* Native rows [y, y+rows) x [x0, x1) into band_native; may yield in ua_read. */
static int band_fill(struct band_plan *b, unsigned y, unsigned rows)
{
    unsigned fb=b->fmt.bytes, span=(b->x1-b->x0)*fb;
    unsigned l=b->x0>b->ox ? b->x0 : b->ox, r=b->x1<b->ox+b->w ? b->x1 : b->ox+b->w;
    unsigned ya=y>b->oy ? y : b->oy, yb=y+rows<b->oy+b->h ? y+rows : b->oy+b->h;
    bool visible=l<r && ya<yb;
    for (unsigned i=0;i<rows;i++) {
        uint8_t *row=band_native+i*b->stride;
        if (!visible || y+i<ya || y+i>=yb) memset(row,0,span);
        else {
            if (l>b->x0) memset(row,0,(l-b->x0)*fb);
            if (r<b->x1) memset(row+(r-b->x0)*fb,0,(b->x1-r)*fb);
        }
    }
    if (!visible) return 0;
    unsigned n=b->n, sb=cvp_surface_bytes(b->s.format), first=(l-b->ox)/n, count=(r-b->ox+n-1)/n-first;
    unsigned s0=(ya-b->oy)/n, s1=(yb-1-b->oy)/n+1, run=count*sb, pitch=b->s.pitch;
    int e=0;
    if (!b->pixels && band_lut.identity && n==1) {
        /* Same format: the user rows land at their native place; the only
         * pass left is clearing X, in place. */
        uint8_t *dst=band_native+(ya-y)*b->stride+(l-b->x0)*4;
        if (b->stride==run && pitch==run) e=band_read(b,dst,s0*pitch+first*4,(s1-s0)*run);
        else for (unsigned k=s0;k<s1 && !e;k++) e=band_read(b,dst+(k-s0)*b->stride,k*pitch+first*4,run);
        for (unsigned k=s0;k<s1 && !e;k++) {
            uint8_t *row=dst+(k-s0)*b->stride;
            if (cvp_surface_convert(&band_lut,row,1,0,count,row,run)) e=-EINVAL;
        }
        return e;
    }
    const uint8_t *source; uint32_t source_pitch;
    if (b->pixels) { source=b->pixels+s0*pitch+first*sb; source_pitch=pitch; }
    else {
        if (pitch==run) e=band_read(b,band_source,s0*pitch,(s1-s0)*run);
        else for (unsigned k=s0;k<s1 && !e;k++) e=band_read(b,band_source+(k-s0)*run,k*pitch+first*sb,run);
        source=band_source; source_pitch=run;
    }
    for (unsigned yy=ya;yy<yb && !e;yy++) {
        uint8_t *row=band_native+(yy-y)*b->stride+(l-b->x0)*fb;
        if (cvp_surface_convert(&band_lut,source+((yy-b->oy)/n-s0)*source_pitch,n,(l-b->ox)%n,r-l,
            row,(b->x1-l)*fb)) e=-EINVAL;
    }
    return e;
}
/* fx-swpresent evidence: [display] present at=first|periodic|revoke. us is
 * the wall time from the first user read to the last band write of the
 * frame, preemption included; bytes, bands and reads are per frame; frames,
 * avg_us and max_us cover the lease so far. */
static struct present_record {
    const char *path;
    uint32_t us, bytes, bands, reads, frames, max_us, scale, width, height, bpp;
    uint64_t total_us, logged;
} record;
static uint64_t present_cycles(void) { return g_cpu_tsc && g_tsc_per_ms ? framebuffer_cycles() : 0; }
static uint32_t present_us(uint64_t start_cycles, uint64_t start_ticks)
{
    if (g_cpu_tsc && g_tsc_per_ms) return (uint32_t)((present_cycles()-start_cycles)*1000/g_tsc_per_ms);
    return (uint32_t)((g_ticks-start_ticks)*1000);
}
static void present_log(const struct present_record *r, const char *at, bool periodic)
{
    (periodic ? klog_periodic : klog)("[display] present at=%s path=%s us=%u bytes=%u bands=%u reads=%u frames=%u avg_us=%u max_us=%u scale=%u dst=%ux%ux%u",
        at,r->path ? r->path : "none",r->us,r->bytes,r->bands,r->reads,r->frames,
        r->frames ? (uint32_t)(r->total_us/r->frames) : 0u,r->max_us,r->scale,r->width,r->height,r->bpp);
}
/* Lease lock held. Returns 1 for the first record, 2 for a periodic one. */
static int present_account(const char *path, const struct band_plan *b, uint32_t us, struct present_record *out)
{
    record.path=path; record.us=us; record.bytes=b->bytes; record.bands=b->bands; record.reads=b->reads;
    record.frames++; record.total_us+=us; if (us>record.max_us) record.max_us=us;
    record.scale=b->n; record.width=b->fmt.width; record.height=b->fmt.height; record.bpp=b->fmt.bytes*8u;
    *out=record;
    if (record.frames==1) { record.logged=g_ticks; return 1; }
    if (g_ticks-record.logged>=2000) { record.logged=g_ticks; return 2; }
    return 0;
}

bool display_present_active(void) { return active || transfer || restore_pending; }
/* fx-dinputdirect: the routed mouse input (proc/lease_input.c) belongs to the
 * holder of the active lease only; a single-word read of the current tuple. */
bool display_present_holder(uint32_t pid) { return pid && active && !transfer && holder==pid; }
extern void lease_input_disarm(const char *) __attribute__((weak));
static bool owner_live(uint32_t pid)
{
    struct process *p=proc_find(pid);
    return p && p->state==PROC_LIVE;
}
static bool valid(struct process *p, const struct ciuki_w32_display_args *a)
{
    return active && !transfer && p && p->state==PROC_LIVE && p->pid==holder &&
        a->token==token && a->generation==fb_generation && owner_live(desktop_pid) &&
        grants_display_owner(proc_find(desktop_pid)) &&
        fbdev_get()->present && fbdev_get()->generation==fb_generation;
}
static int revoke(uint32_t expected_token, uint32_t expected_generation, uint32_t expected_holder)
{
    kmutex_lock(&lease_lock);
    if (expected_token && (token!=expected_token || fb_generation!=expected_generation ||
        (active || restore_pending ? holder : retired_holder)!=expected_holder)) {
        kmutex_unlock(&lease_lock); return -EACCES;
    }
    if (transfer) { kmutex_unlock(&lease_lock); return -EBUSY; }
    if (!active && !restore_pending) { kmutex_unlock(&lease_lock); return expected_token ? 1 : 0; }
    if (restore_pending && !deadline_passed(restore_retry_after)) {
        int e=-EAGAIN;
        kmutex_unlock(&lease_lock); return e;
    }
    bool retiring=active;
    if (active) { restore_attempts=0; restore_pending=true; }
    active=false; transfer=true; /* invalid before a parked pin/copy can resume */
    /* fx-dinputdirect: input returns to the desktop with the lease, at once. */
    if (lease_input_disarm) lease_input_disarm("revoke");
    if (lease_perf_end) lease_perf_end(token);
    bool fallback=restore_attempts>=3;
    if (restore_attempts<3) restore_attempts++;
    uint32_t pid=desktop_pid, key=token;
    uint16_t mode=saved_mode;
    struct present_record summary=record;
    kmutex_unlock(&lease_lock);
    if (summary.frames && retiring) present_log(&summary,"revoke",false);
    struct process *d=proc_find(pid);
    int e=d ? display_return_for_present(d,mode,fallback) : -ESRCH;
    /* Admission did not program a mode. Keep its retry outside the budget
     * reserved for failed hardware transactions. */
    if (!fallback && restore_transient(e)) restore_attempts--;
    if (e && !fallback && restore_attempts>=3 && d) e=display_return_for_present(d,mode,true);
    if (!e) e=grants_display_suspend(false);
    if (!e) {
        struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
        if (display_recovery_query(&q) || q.state!=CIUKI_DISPLAY_RECOVERY_TEXT) display_present_returned();
    }
    kmutex_lock(&lease_lock);
    if (!e) { retired_holder=holder; holder=desktop_pid=0; restore_pending=false; }
    else { restore_retry_after=deadline_after_ms(restore_attempts>=3 ? 1000u : 50u*(restore_attempts ? restore_attempts : 1u)); }
    transfer=false;
    kmutex_unlock(&lease_lock);
    klog("[display] present_lease=revoke token=%u result=%d",key,e);
    return e ? e : 1;
}
int display_present_revoke_kernel(void) { return revoke(0,0,0); }
void display_present_process_exit(struct process *p)
{
    kmutex_lock(&lease_lock);
    uint32_t key=token, generation=fb_generation, pid=holder;
    bool needed=p && (active || restore_pending) && (p->pid==holder || p->pid==desktop_pid);
    kmutex_unlock(&lease_lock);
    if (needed) (void)revoke(key,generation,pid);
}
/* fx-q3front: Windows 98/XP end an exclusive full-screen mode on the secure
 * attention sequence (the display returns to the desktop before Winlogon's
 * desktop or the Close Program dialog appears). The keyboard IRQ only
 * counts the request; this worker revokes and records it, independently of
 * PID 1 reaching secure_console_poll. */
static volatile uint32_t attention_requests;
static uint32_t attention_seen;
static bool attention_revoke; /* lease lock */
void display_present_attention(void) { attention_requests++; }
void display_present_poll(void)
{
    uint32_t attention_now=attention_requests;
    bool attention=attention_now!=attention_seen;
    attention_seen=attention_now;
    kmutex_lock(&lease_lock);
    uint32_t key=token, generation=fb_generation, pid=holder;
    bool leased=active || restore_pending, was_active=active, was_pending=restore_pending;
    if (attention && leased) attention_revoke=true;
    bool needed=(attention_revoke && active) || (restore_pending && deadline_passed(restore_retry_after)) ||
        (active && (!owner_live(holder) || !owner_live(desktop_pid) ||
        !grants_display_owner(proc_find(desktop_pid)) ||
        !present_client(proc_find(desktop_pid),holder) ||
        (awaiting_first_frame && deadline_passed(first_frame_deadline))));
    if (!active && !restore_pending) attention_revoke=false;
    kmutex_unlock(&lease_lock);
    if (attention) klog("[display] present_lease=attention holder=%u active=%d restore_pending=%d",pid,(int)was_active,(int)was_pending);
    if (needed) (void)revoke(key,generation,pid);
}
extern int render3d_native_prepare(void) __attribute__((weak));
static int grant(struct process *d, struct ciuki_w32_display_args *a)
{
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    if (display_recovery_query(&q) || q.state!=CIUKI_DISPLAY_RECOVERY_NORMAL) return -EBUSY;
    struct process *p=proc_find(a->pid);
    if (!p || (p->personality!=PROC_WIN32 && p->personality!=PROC_NATIVE) || p->state!=PROC_LIVE) return -ESRCH;
    if (!cvp_surface_valid(&a->surface) || a->scale>3 || a->mode>UINT16_MAX) return -EINVAL;
    kmutex_lock(&lease_lock);
    if (active || transfer || restore_pending || frame_running || display_fullscreen_active()) {
        uint32_t owner=holder;
        bool held=active, moving=transfer, frame=frame_running, fullscreen=display_fullscreen_active();
        kmutex_unlock(&lease_lock);
        klog("[display] present_lease=refused pid=%u holder=%u active=%u transfer=%u frame=%u fullscreen=%u",
            a->pid,owner,held,moving,frame,fullscreen);
        return -EBUSY;
    }
    /* Reserve a never-reused interval before entering a sleeping transaction. */
    uint32_t fresh=gen_alloc();
    if (!fresh) { kmutex_unlock(&lease_lock); return -EOVERFLOW; }
    transfer=true;
    saved_mode=fbdev_get()->mode_id;
    uint32_t before_generation=fbdev_get()->generation;
    kmutex_unlock(&lease_lock);
    const char *stage="worker";
    int e=display_worker_start();
    bool suspended=false;
    if (!e) { stage="suspend"; e=grants_display_suspend(true); suspended=!e; }
    if (!e) fbdev_cursor_hide();
    if (!e) { stage="mode"; e=supervisor_interactive_test(&g_boot) ? -EIO : display_set_for_present(d,(uint16_t)a->mode,true); }
    const struct fb_device *f=fbdev_get();
    unsigned chosen=cvp_surface_scale(&a->surface,f->width,f->height,a->scale);
    if (!e && (!chosen || (f->bpp!=8 && f->bpp!=16 && f->bpp!=32))) { stage="layout"; e=-EOPNOTSUPP; }
    /* Qualification belongs to its background worker. GL QUERY/OPEN can
     * wait for admission and rebind retained evidence after this lease is
     * published; the desktop must not wait for CPU probes while suspended. */
    /* Transactions can yield; re-prove both process identities on publication. */
    if (!e && (!owner_live(a->pid) || !owner_live(d->pid))) { stage="identity"; e=-ESRCH; }
    if (!e && !present_client(d,a->pid)) { stage="peer"; e=-EPERM; }
    if (e) {
        if (suspended && f->mode_id!=saved_mode) {
            int rollback=display_set_for_present(d,saved_mode,true);
            if (rollback) {
                klog("[display] present_lease=rollback mode=%u error=%d",saved_mode,rollback);
                e=rollback;
            }
        }
        if (suspended) (void)grants_display_suspend(false);
        if (f->present && f->generation!=before_generation) display_present_returned();
    }
    kmutex_lock(&lease_lock);
    if (!e) {
        holder=a->pid; desktop_pid=d->pid; token=fresh; fb_generation=f->generation;
        scale=chosen; layout=a->surface; next_frame=0;
        awaiting_first_frame=true; first_frame_deadline=deadline_after_ms(10000); granted_ticks=g_ticks;
        method_recorded=false;
        whole_frame=true; record=(struct present_record){0};
        for (unsigned i=0;i<256;++i) {
            palette[i]=0;
            gamma.red[i]=gamma.green[i]=gamma.blue[i]=(uint16_t)(i*257);
        }
        active=true;
        if (lease_perf_begin) lease_perf_begin(holder,desktop_pid,token,fb_generation);
        a->token=token; a->generation=fb_generation; a->scale=scale;
    }
    transfer=false;
    kmutex_unlock(&lease_lock);
    klog("[display] present_lease=grant pid=%u token=%u generation=%u scale=%u result=%d stage=%s mode=%u desktop_mode=%u",
        a->pid,fresh,fb_generation,chosen,e,e ? stage : "published",a->mode,saved_mode);
    return e;
}
/* fx-selftest2: the display half of a Win32 lease without a client (the
 * Quake III Demo leases of T23 74f361b1 failed here): grant's suspend,
 * cursor hide, delegated mode set and 3D preparation, a hold, then revoke's
 * restore, resume and repaint request. transfer excludes a real lease. */
int display_present_selftest(uint16_t mode, uint32_t hold_ms, struct display_lease_selftest *out)
{
    *out=(struct display_lease_selftest){.mode=mode};
    struct process *d=proc_find(supervisor_desktop_pid());
    if (!d || d->state!=PROC_LIVE) return -ESRCH;
    kmutex_lock(&lease_lock);
    if (active || transfer || restore_pending || frame_running || display_fullscreen_active()) {
        kmutex_unlock(&lease_lock); return -EBUSY;
    }
    transfer=true;
    uint16_t desktop_mode=fbdev_get()->mode_id;
    out->desktop_mode=desktop_mode; out->before_generation=fbdev_get()->generation;
    kmutex_unlock(&lease_lock);
    int e=display_worker_start();
    bool suspended=false;
    /* The grant reserves admission before draining existing presenters. */
    if (!e) e=grants_display_suspend(true);
    out->suspend=e; suspended=!e;
    if (!e) fbdev_cursor_hide();
    uint64_t t0=g_ticks;
    if (!e) e=out->set=display_set_for_present(d,mode,true);
    out->set_ms=(uint32_t)(g_ticks-t0);
    const struct fb_device *f=fbdev_get();
    out->width=f->width; out->height=f->height; out->bpp=f->bpp; out->lease_generation=f->generation;
    if (!e && render3d_native_prepare) out->prepare=render3d_native_prepare();
    if (!e) task_sleep_ms(hold_ms);
    t0=g_ticks;
    if (suspended) out->restore=display_set_for_present(d,desktop_mode,true);
    out->restore_ms=(uint32_t)(g_ticks-t0);
    out->restored_mode=fbdev_get()->mode_id;
    if (suspended) out->resume=grants_display_suspend(false);
    if (suspended && !out->restore && !out->resume && fbdev_get()->present) display_present_returned();
    kmutex_lock(&lease_lock);
    transfer=false;
    kmutex_unlock(&lease_lock);
    klog("[display] present_selftest mode=%u suspend=%d set=%d prepare=%d restore=%d resume=%d set_ms=%u restore_ms=%u",
        mode,out->suspend,out->set,out->prepare,out->restore,out->resume,out->set_ms,out->restore_ms);
    return e ? e : out->restore ? out->restore : out->resume;
}
struct frame_operation { struct uaddr *memory; struct ua_pin pin; uint32_t page; bool pinned, running; };
static void frame_cleanup(void *arg)
{
    struct frame_operation *op=arg;
    if (op->pinned) ua_unpin(op->memory,&op->pin);
    if (op->page) pmm_free(op->page);
    if (op->running) {
        kmutex_lock(&lease_lock); frame_running=false; kmutex_unlock(&lease_lock);
    }
}
/* FRAME damage (present_abi.h): count=0 is the whole surface; otherwise
 * first=y<<16|x and count=height<<16|width in surface pixels. */
static int frame_damage(const struct ciuki_present_surface *s, const struct ciuki_w32_display_args *a, unsigned d[4])
{
    if (!a->count) return 0;
    d[0]=a->first&0xffffu; d[1]=a->first>>16; d[2]=a->count&0xffffu; d[3]=a->count>>16;
    if (!d[2] || !d[3] || d[0]>=s->width || d[2]>s->width-d[0] || d[1]>=s->height || d[3]>s->height-d[1]) return -EINVAL;
    return 1;
}
static int frame(struct proc_thread *t, struct ciuki_w32_display_args *a)
{
    struct process *p=t->process;
    unsigned damage[4];
    kmutex_lock(&lease_lock);
    if (!valid(p,a)) { kmutex_unlock(&lease_lock); return -EACCES; }
    if (frame_running) { kmutex_unlock(&lease_lock); return -EBUSY; }
    struct ciuki_present_surface s=layout;
    struct fb_device f=*fbdev_get();
    unsigned n=scale;
    int partial=frame_damage(&s,a,damage);
    if (partial<0 || (uint64_t)a->address+s.size>UINT32_MAX) {
        kmutex_unlock(&lease_lock); return partial<0 ? partial : -EFAULT;
    }
    if (whole_frame) partial=0;
    uint64_t deadline=next_frame;
    cvp_format fmt=band_format(&f);
    /* PALETTE/GAMMA are refused while frame_running: the tables stay exact. */
    int e=cvp_surface_lut_init(&band_lut,&s,palette,&gamma,&fmt) ? -EINVAL : 0;
    if (!e) frame_running=true;
    kmutex_unlock(&lease_lock);
    if (e) return e;
    struct frame_operation op={.memory=p->memory,.running=true};
    t->cleanup=frame_cleanup; t->operation=&op;
    while (g_ticks*UINT64_C(1000000)<deadline) {
        task_sleep_ms(1);
        kmutex_lock(&lease_lock);
        bool ok=valid(p,a);
        kmutex_unlock(&lease_lock);
        if (!ok) { e=-EACCES; break; }
    }
    unsigned sb=cvp_surface_bytes(s.format);
    if (!e) {
        /* Only the damaged source rows are pinned. */
        uint32_t base=partial ? a->address+damage[1]*s.pitch : a->address;
        uint32_t bytes=partial ? (damage[3]-1)*s.pitch+(damage[0]+damage[2])*sb : s.size;
        e=ua_pin(p->memory,&op.pin,base,bytes,false);
        op.pinned=!e;
    }
    struct band_plan plan;
    band_plan_init(&plan,&s,&f,n,partial ? damage : NULL);
    plan.memory=p->memory; plan.address=a->address;
    uint64_t start_cycles=present_cycles(), start_ticks=g_ticks;
    for (unsigned y=plan.y0;y<plan.y1 && !e;) {
        unsigned rows=plan.y1-y<plan.band_rows ? plan.y1-y : plan.band_rows;
        e=band_fill(&plan,y,rows);
        /* Pin and reads may yield. The final proof is under the same lock
         * as revocation and spans the complete bounded native write. */
        kmutex_lock(&lease_lock);
        if (!e && !valid(p,a)) e=-EACCES;
        if (!e) e=fbdev_present_native_rows(a->generation,plan.x0,y,plan.x1-plan.x0,rows,band_native,plan.stride);
        kmutex_unlock(&lease_lock);
        if (!e) { plan.bands++; plan.bytes+=rows*(plan.x1-plan.x0)*plan.fmt.bytes; }
        y+=rows;
        kpreempt_point();
    }
    uint32_t us=present_us(start_cycles,start_ticks);
    kmutex_lock(&lease_lock);
    if (!e && !valid(p,a)) e=-EACCES;
    bool first=false;
    int log=0;
    struct present_record snapshot;
    if (!e) {
        next_frame=cvp_present_deadline(g_ticks*UINT64_C(1000000));
        first=awaiting_first_frame;
        awaiting_first_frame=false;
        if (!partial) whole_frame=false;
        log=present_account(partial ? "copy-damage" : "copy",&plan,us,&snapshot);
    }
    kmutex_unlock(&lease_lock);
    if (first) first_frame_record(p->pid,a->token,"copy");
    if (log) present_log(&snapshot,log==1 ? "first" : "periodic",log==2);
    t->cleanup=0; t->operation=0; frame_cleanup(&op);
    return e;
}
/* Completed owned-copy presentation. A matching tiled receipt can go
 * directly to the authorized native scanout; conversion/gamma uses CPU. */
struct render3d_service;
extern int render3d_scanout(struct render3d_service *,uint32_t,const struct ciuki_w32_render3d_args *,
                           const struct fb_device *) __attribute__((weak));
int display_present_render3d(void *service, uint32_t pid,
    const struct ciuki_w32_render3d_args *r, const void *pixels, uint32_t bytes)
{
    struct ciuki_w32_display_args a={.token=r->token,.generation=r->generation};
    struct process *p=proc_find(pid);
    /* NULL pixels: the frame is GPU-resident; only the direct native path
     * may run, -EOPNOTSUPP asks the caller for the read-back CPU copy. */
    kmutex_lock(&lease_lock);
    int e=!valid(p,&a) ? -EACCES : frame_running ? -EBUSY : 0;
    struct ciuki_present_surface s=layout;
    struct fb_device f=*fbdev_get();
    unsigned n=scale;
    if (!e && (s.format!=CIUKI_PRESENT_XRGB8888 || s.width!=r->width ||
        s.height!=r->height || s.pitch!=r->pitch || s.size!=bytes)) e=-EOPNOTSUPP;
    bool direct=n==1 && s.width<=f.width && s.height<=f.height && service && render3d_scanout;
    const char *how="render3d-copy";
    struct method_record method={0}; bool method_log_now=false;
    if (!e && !pixels && !direct)
        method_log_now=method_take(&method,"copy",n!=1 ? "scale" : !service || !render3d_scanout ?
            "no-scanout" : "size",pid,-EOPNOTSUPP);
    if (!e && !pixels && !direct) e=-EOPNOTSUPP;
    cvp_format fmt=band_format(&f);
    if (!e && pixels && cvp_surface_lut_init(&band_lut,&s,palette,&gamma,&fmt)) e=-EINVAL;
    if (!e) frame_running=true;
    kmutex_unlock(&lease_lock);
    if (method_log_now) method_log(&method);
    if (e) return e;
    struct band_plan plan;
    band_plan_init(&plan,&s,&f,n,NULL);
    plan.pixels=pixels;
    uint64_t start_cycles=present_cycles(), start_ticks=g_ticks;
    if (direct) {
        /* A passing presenter/drawing conflict (2D activation, a cursor or
         * console write) is retried briefly outside the lease lock: one busy
         * moment must not fail SwapBuffers, which Quake III treats as fatal. */
        for (unsigned attempt=0;attempt<20;attempt++) {
            if (attempt) task_sleep_ms(1);
            kmutex_lock(&lease_lock);
            bool identity=true;
            for (unsigned i=0;i<256 && identity;i++)
                if (gamma.red[i]!=i*257u || gamma.green[i]!=i*257u || gamma.blue[i]!=i*257u) identity=false;
            e=!valid(proc_find(pid),&a) ? -EACCES : !identity ? -EOPNOTSUPP : render3d_scanout(service,pid,r,&f);
            /* A non-identity device gamma ramp (Quake III's overbright bits
             * on SetDeviceGammaRamp) has no hardware LUT service here: the
             * frame is read back and the CPU copy applies the ramp. */
            if (!e) method_log_now=method_take(&method,"blit","render3d-scanout",pid,0);
            else if (e==-EOPNOTSUPP)
                method_log_now=method_take(&method,"copy",!identity ? "gamma" : "scanout-refused",pid,e);
            kmutex_unlock(&lease_lock);
            if (e!=-EBUSY) break;
        }
        if (method_log_now) { method_log(&method); method_log_now=false; }
        if (e!=-EOPNOTSUPP || !pixels) { how="render3d"; goto complete; }
        e=0;
    }
    /* fx-swpresent: the same bands as frame(), reading the owned copy. */
    for (unsigned y=0;y<plan.y1 && !e;) {
        unsigned rows=plan.y1-y<plan.band_rows ? plan.y1-y : plan.band_rows;
        e=band_fill(&plan,y,rows);
        kmutex_lock(&lease_lock);
        if (!e && !valid(proc_find(pid),&a)) e=-EACCES;
        if (!e) e=fbdev_present_native_rows(a.generation,0,y,plan.x1,rows,band_native,plan.stride);
        kmutex_unlock(&lease_lock);
        if (!e) { plan.bands++; plan.bytes+=rows*plan.x1*plan.fmt.bytes; }
        y+=rows;
        kpreempt_point();
    }
complete:;
    uint32_t us=present_us(start_cycles,start_ticks);
    kmutex_lock(&lease_lock);
    if (!e && !valid(proc_find(pid),&a)) e=-EACCES;
    bool first=false;
    int log=0;
    struct present_record snapshot;
    if (!e) {
        next_frame=cvp_present_deadline(g_ticks*UINT64_C(1000000));
        first=awaiting_first_frame;
        awaiting_first_frame=false;
        whole_frame=false;
        log=present_account(how,&plan,us,&snapshot);
    }
    frame_running=false;
    kmutex_unlock(&lease_lock);
    if (first) first_frame_record(pid,a.token,how);
    if (log) present_log(&snapshot,log==1 ? "first" : "periodic",log==2);
    return e;
}
bool display_present_drm_live(uint32_t pid,uint32_t t,uint32_t generation)
{
    struct ciuki_w32_display_args a={.token=t,.generation=generation};
    kmutex_lock(&lease_lock);
    bool live=valid(proc_find(pid),&a);
    kmutex_unlock(&lease_lock); return live;
}
/* Static Mesa control shares the present lease and frame exclusion. The
 * device callback receives only copied RAM while mode/revoke is excluded. */
int display_present_drm_control(void *opaque,uint32_t pid,struct ciuki_w32_render3d_args *r,
    void *data,uint32_t bytes,int (*dispatch)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *))
{
    struct ciuki_w32_display_args lease={.token=r->token,.generation=r->generation};
    kmutex_lock(&lease_lock);
    int e=!valid(proc_find(pid),&lease) ? -EACCES : frame_running ? -EBUSY : 0;
    struct fb_device fb=*fbdev_get();
    if(!e && (scale!=1 || layout.width!=r->width || layout.height!=r->height)) e=-EOPNOTSUPP;
    if(!e) frame_running=true;
    kmutex_unlock(&lease_lock);
    if(e) return e;
    e=dispatch(opaque,pid,r,data,bytes,&fb);
    kmutex_lock(&lease_lock);
    if(!e && !valid(proc_find(pid),&lease)) e=-EACCES;
    bool first=false;
    struct method_record method={0}; bool method_log_now=false;
    if(!e && r->kind==CIUKI_DRM_PRESENT) {
        first=awaiting_first_frame; awaiting_first_frame=false; whole_frame=false;
        next_frame=cvp_present_deadline(g_ticks*UINT64_C(1000000));
    }
    if(!e && (r->kind==CIUKI_DRM_PRESENT || r->kind==CIUKI_DRM_PRESENT_PLANE))
        method_log_now=method_take(&method,"blit","drm-swap",pid,0);
    frame_running=false;
    kmutex_unlock(&lease_lock);
    if(method_log_now) method_log(&method);
    if(first) first_frame_record(pid,lease.token,"mesa");
    return e;
}
struct capture_operation { struct uaddr *memory; struct ua_pin pin; uint32_t base, pages; bool pinned; };
static void capture_cleanup(void *arg)
{
    struct capture_operation *op=arg;
    if (op->pinned) ua_unpin(op->memory,&op->pin);
    for (unsigned i=0;i<op->pages;i++) pmm_free(op->base+i*PAGE_SIZE);
}
static int capture_valid(struct process *p, const struct ciuki_w32_display_args *a)
{
    if (p->pid!=supervisor_desktop_pid() || p->pid!=desktop_pid || !grants_display_owner(p)) return -EPERM;
    if (!active || transfer || a->pid!=holder || a->token!=token || a->generation!=fb_generation ||
        !valid(proc_find(holder),a) || !present_client(p,holder)) return -EACCES;
    return frame_running || awaiting_first_frame ? -EAGAIN : 0;
}
static unsigned capture_component(uint32_t value, unsigned bits)
{
    if (bits==5) return (value<<3)|(value>>2);
    if (bits==6) return (value<<2)|(value>>4);
    return value*255/((1u<<bits)-1);
}
static int capture(struct proc_thread *t, struct ciuki_w32_display_args *a)
{
    kmutex_lock(&lease_lock);
    int e=capture_valid(t->process,a);
    struct fb_device f=*fbdev_get();
    if (!e && (!f.width || !f.height || f.width>2048 || f.height>2048 ||
        !f.red_size || f.red_size>8 || !f.green_size || f.green_size>8 || !f.blue_size || f.blue_size>8 ||
        f.red_pos+f.red_size>f.bpp || f.green_pos+f.green_size>f.bpp || f.blue_pos+f.blue_size>f.bpp)) e=-EINVAL;
    uint32_t bytes=!e ? f.width*f.height*4 : 0;
    if (!e) a->surface=(struct ciuki_present_surface){f.width,f.height,f.width*4,bytes,CIUKI_PRESENT_XRGB8888};
    kmutex_unlock(&lease_lock);
    if (e || !a->address) return e;
    if (a->count<bytes) return -ENOSPC;
    struct capture_operation op={.memory=t->process->memory};
    t->cleanup=capture_cleanup; t->operation=&op;
    e=ua_pin(op.memory,&op.pin,a->address,bytes,true); op.pinned=!e;
    if (!e) {
        unsigned pages=(bytes+PAGE_SIZE-1)/PAGE_SIZE;
        op.base=pmm_alloc_contig(pages);
        if (!op.base) e=-ENOMEM;
        else op.pages=pages;
    }
    kmutex_lock(&lease_lock);
    if (!e) e=capture_valid(t->process,a);
    if (!e) e=fbdev_capture(a->generation,P2V(op.base),bytes);
    kmutex_unlock(&lease_lock);
    /* Expand the immutable native snapshot outside both display locks.
     * Backwards traversal lets RGB565 expand in place without a second copy. */
    if (!e) {
        uint8_t *raw=P2V(op.base); uint32_t *rgb=(void *)raw;
        for (unsigned i=f.width*f.height;i--;) {
            uint32_t v=0;
            for (unsigned b=0;b<f.bpp/8;b++) v|=(uint32_t)raw[i*(f.bpp/8)+b]<<(b*8);
            unsigned r=(v>>f.red_pos)&((1u<<f.red_size)-1);
            unsigned g=(v>>f.green_pos)&((1u<<f.green_size)-1);
            unsigned b=(v>>f.blue_pos)&((1u<<f.blue_size)-1);
            r=capture_component(r,f.red_size);g=capture_component(g,f.green_size);b=capture_component(b,f.blue_size);
            rgb[i]=(r<<16)|(g<<8)|b;
            if (!(i&4095)) kpreempt_point();
        }
    }
    /* User copies may fault/yield: all display locks have been released. */
    if (!e) e=ua_write(op.memory,a->address,P2V(op.base),bytes);
    t->cleanup=0; t->operation=0; capture_cleanup(&op);
    return e;
}
/* fx-ota ssh: the panel snapshot for the SSH service lineage (ciuki-screenshot).
 * The same native-byte capture as the desktop's W32_DISPLAY_CAPTURE, without a
 * present lease: it reads what the panel shows (desktop, fullscreen program or
 * DOS session) at that instant. Authorization is the caller's (file_dispatch). */
int display_capture_system(struct process *p, uint32_t record)
{
    struct ciuki_display_capture q;
    int e=copy_from_user(&q,record,sizeof(q));
    if (e) return e;
    if (q.version!=CIUKI_DISPLAY_CAPTURE_VERSION || q.size!=sizeof(q) || q.bytes ||
        q.reserved[0] || q.reserved[1] || q.reserved[2]) return -EINVAL;
    struct fb_device f=*fbdev_get();
    if (!f.present || !f.width || !f.height || f.width>2048 || f.height>2048 ||
        !f.red_size || f.red_size>8 || !f.green_size || f.green_size>8 || !f.blue_size || f.blue_size>8 ||
        f.red_pos+f.red_size>f.bpp || f.green_pos+f.green_size>f.bpp || f.blue_pos+f.blue_size>f.bpp ||
        (f.bpp!=8 && f.bpp!=16 && f.bpp!=32)) return -ENODEV;
    uint32_t bytes=f.width*f.height*4;
    q.width=f.width; q.height=f.height; q.pitch=f.width*4; q.format=CIUKI_DISPLAY_CAPTURE_XRGB8888; q.bytes=bytes;
    if (!q.address) return copy_to_user(record,&q,sizeof(q));
    if (q.capacity<bytes) return -ENOSPC;
    struct proc_thread *t=proc_thread_for(g_current);
    if (!t || t->process!=p) return -EPERM;
    /* Bands of rows: the band buffer holds the XRGB8888 output of its rows
     * (4 bytes a pixel, at most 64 KiB; 2048 px = 8 KiB a row) and the native
     * rows are captured into the same buffer first (8, 16 or 32 bits a pixel:
     * never larger than the output), then expanded in place backwards. The
     * user buffer is pinned for the whole copy. */
    unsigned bytes_per_pixel=f.bpp/8;
    unsigned band_rows=65536u/(f.width*4);
    if (!band_rows) band_rows=1;
    unsigned band_bytes=band_rows*f.width*4;
    unsigned band_pages=(band_bytes+PAGE_SIZE-1)/PAGE_SIZE;
    struct capture_operation op={.memory=p->memory};
    t->cleanup=capture_cleanup; t->operation=&op;
    e=ua_pin(op.memory,&op.pin,q.address,bytes,true); op.pinned=!e;
    if (!e) {
        op.base=pmm_alloc_contig(band_pages);
        if (!op.base) e=-ENOMEM;
        else op.pages=band_pages;
    }
    for (unsigned y=0;!e && y<f.height;y+=band_rows) {
        unsigned rows=y+band_rows<=f.height ? band_rows : f.height-y;
        uint8_t *raw=P2V(op.base);
        e=fbdev_capture_rows(f.generation,y,rows,raw,band_bytes);
        if (e) break;
        /* Expand the native rows in place, backwards (RGB565 grows). */
        uint32_t *rgb=(void *)raw;
        for (unsigned i=f.width*rows;i--;) {
            uint32_t v=0;
            for (unsigned b=0;b<bytes_per_pixel;b++) v|=(uint32_t)raw[i*bytes_per_pixel+b]<<(b*8);
            unsigned r=(v>>f.red_pos)&((1u<<f.red_size)-1);
            unsigned g=(v>>f.green_pos)&((1u<<f.green_size)-1);
            unsigned bl=(v>>f.blue_pos)&((1u<<f.blue_size)-1);
            r=capture_component(r,f.red_size);g=capture_component(g,f.green_size);bl=capture_component(bl,f.blue_size);
            rgb[i]=(r<<16)|(g<<8)|bl;
        }
        kpreempt_point();
        e=ua_write(op.memory,q.address+y*f.width*4,raw,f.width*rows*4);
    }
    t->cleanup=0; t->operation=0; capture_cleanup(&op);
    return e ? e : copy_to_user(record,&q,sizeof(q));
}
uint32_t w32_display_call(struct proc_thread *t, struct ciuki_w32_display_args *a)
{
    struct process *p=t->process;
    int e=0;
    if (a->action==W32_DISPLAY_GRANT || a->action==W32_DISPLAY_REVOKE) {
        if (p->pid!=supervisor_desktop_pid() || !grants_display_owner(p)) e=-EPERM;
        else if (a->action==W32_DISPLAY_GRANT && !present_client(p,a->pid)) e=-EPERM;
        else if (a->action==W32_DISPLAY_GRANT) e=grant(p,a);
        else {
            e=a->token ? revoke(a->token,a->generation,a->pid) : -EACCES;
            if (e>0) e=0;
        }
    } else if (a->action==W32_DISPLAY_CAPTURE) e=capture(t,a);
    else if (a->action==W32_DISPLAY_FRAME) e=frame(t,a);
    else if (a->action==W32_DISPLAY_PALETTE || a->action==W32_DISPLAY_GAMMA) {
        /* One page is larger than either LUT; copy user bytes outside the lock. */
        unsigned bytes=a->action==W32_DISPLAY_GAMMA ? sizeof(gamma) : a->count*4;
        if (a->action==W32_DISPLAY_PALETTE && (!a->count || a->first>=256 || a->count>256-a->first)) e=-EINVAL;
        kmutex_lock(&lease_lock);
        if (!e && !valid(p,a)) e=-EACCES;
        kmutex_unlock(&lease_lock);
        struct frame_operation op={.memory=p->memory};
        t->cleanup=frame_cleanup; t->operation=&op;
        if (!e) {
            e=ua_pin(p->memory,&op.pin,a->address,bytes,false);
            op.pinned=!e;
        }
        if (!e && !(op.page=pmm_alloc())) e=-ENOMEM;
        if (!e) e=copy_from_user(P2V(op.page),a->address,bytes);
        kmutex_lock(&lease_lock);
        if (!e && (!valid(p,a) || frame_running)) e=frame_running ? -EBUSY : -EACCES;
        if (!e) {
            if (a->action==W32_DISPLAY_GAMMA) memcpy(&gamma,P2V(op.page),sizeof(gamma));
            else cvp_palette_update(palette,a->first,a->count,P2V(op.page));
            whole_frame=true; /* every visible pixel may change */
        }
        kmutex_unlock(&lease_lock);
        t->cleanup=0; t->operation=0; frame_cleanup(&op);
    } else e=-EINVAL;
    a->error=e<0 ? (uint32_t)-e : 0; a->result=!e;
    return 0;
}
