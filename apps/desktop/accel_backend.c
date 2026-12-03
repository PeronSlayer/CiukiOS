/* fx-deskaccel: the desktop's 2D acceleration backend (see accel_backend.h).
 *
 * Three parts:
 *  1. The EXA hook set behind one table per backend: the kernel's engine
 *     (CIUKI_SYS_DISPLAY_ACCEL, any family's accel_ops) and a CPU model.
 *  2. The lazy RAM frame: an engine move leaves the RAM frame older than the
 *     scanout where the window was carried ("stale"), instead of memmoving
 *     the whole window in RAM every frame. Readers of those RAM pixels
 *     recompose them first; idle turns recompose them in bounded slices.
 *  3. The off-screen memory manager of xorg-server 1.7.7 (exa/exa_offscreen.c,
 *     compiled from the generated view third_party/xorg-server-headers/ciuki/
 *     exa_offscreen.inc) placing the wallpaper and window caches in the
 *     engine-only rows the kernel offers (CIUKI_ACCEL_OFFSCREEN).
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "accel_backend.h"
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern unsigned desk_access_overlay(const struct desktop *, struct desk_box *) __attribute__((weak));

int desk_accel_lazy_disabled, desk_accel_band_disabled, desk_accel_flip_mode;
void (*desk_accel_spin_hook)(struct desktop *, uint64_t until);

/* ---------------------------------------------------------------------
 * EXA off-screen manager glue. The view is upstream text; these are the
 * names it expects from exa_priv.h (ExaScreenPrivRec: info, offScreenCounter,
 * numOffscreenAvailable; ExaDriverRec: offScreenBase, memorySize,
 * offScreenAreas) and from the server (xalloc/xfree, Bool, pointer).
 * Area records come from a fixed pool: the desktop allocates nothing after
 * its first frame (f2-55/f2-60). */
#define DESK_EXA_AREAS 32
struct _ExaOffscreenArea;
typedef int Bool;
typedef void *pointer;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define DEBUG_OFFSCREEN 0
struct desk_exa_info {
    unsigned long offScreenBase, memorySize;
    struct _ExaOffscreenArea *offScreenAreas;
};
typedef struct {
    struct desk_exa_info *info;
    unsigned offScreenCounter;
    int numOffscreenAvailable;
} ExaScreenPrivRec, *ExaScreenPrivPtr;
struct desk_accel_state;
typedef struct desk_exa_screen {
    ExaScreenPrivRec priv;
    struct desk_exa_info info;
    struct desk_accel_state *owner;
} *ScreenPtr;
#define ExaScreenPriv(s) ExaScreenPrivPtr pExaScr = &(s)->priv
static void *exa_xalloc(size_t);
static void exa_xfree(void *);
#define xalloc(n) exa_xalloc(n)
#define xfree(p) exa_xfree(p)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../third_party/xorg-server-headers/ciuki/exa_offscreen.inc"
#pragma GCC diagnostic pop
#undef xalloc
#undef xfree

/* ---------------------------------------------------------------------
 * Per-desktop state. */
#define DESK_ACCEL_STALE_MAX 64
#define DESK_ACCEL_IDLE_NS 250000000ull  /* stale untouched this long: settle when idle */
#define DESK_ACCEL_IDLE_PX 65536u        /* pixels composed per idle turn (~0.8 ms on the T23) */
#define DESK_ACCEL_LATE_NS 2000000ull    /* a blank this recent counts as reached */
/* fx-deskaccel round 6: the phase is re-anchored with the kernel's retrace
 * wait when the last retrace seen is older than this and the next is this
 * near; the engine rate assumed before the first timed copy (ns per 1,024
 * pixels: 16 ns/pixel, above the T23's measured 12.6-14.5). */
#define DESK_ACCEL_ANCHOR_AGE_NS 250000000ull
#define DESK_ACCEL_ANCHOR_WAIT_NS 1500000ull
#define DESK_ACCEL_RATE_GUESS 16384ull
struct desk_accel_state {
    /* fx-deskaccel round 4: flip_batch/_refused at the last record. fx-endtask:
     * read from desk_stats_total; d->stats restarts every 2 s sample, so a
     * difference with it underflowed across a sample boundary. */
    uint64_t flip_batch_reported, flip_refused_reported;
    struct desk_box stale[DESK_ACCEL_STALE_MAX];
    unsigned stale_count;
    uint64_t stale_ns;
    struct desk_exa_screen screen;
    ExaOffscreenArea pool[DESK_EXA_AREAS];
    unsigned char used[DESK_EXA_AREAS];
    ExaOffscreenArea *area[DESK_VRAM_ENTRIES];
    ExaOffscreenArea *band;   /* staging rows of banded downward moves */
    ExaOffscreenArea *page;   /* fx-deskaccel round 3: page 1 of the page flip (locked) */
    /* Engine rate from timed window-move copies (ns per 1,024 pixels,
     * smoothed); flip_off: the kernel/driver offers no CIUKI_ACCEL_FLIP. */
    uint64_t rate_ns_kpx;
    int flip_off, flip_known;
    uint32_t first, end, epoch, row_bytes;
    int exa_ready, vblank_off;
    /* Phase lock: the last blank seen (time the wait returned), the call's
     * offset into its frame, and the measured refresh period. */
    uint64_t blank_ns, blank_prev_ns, call_ns, period_ns;
    int blank_frame;
    /* fx-deskaccel round 6: the refresh the kernel measured for this display
     * generation (CIUKI_ACCEL_REFRESH): period, vertical total and sync
     * start lines (0: not read); timing_generation + 1 once asked. */
    uint32_t vtotal, vsync, timing_generation;
    int timing_deferred;   /* fx-animfluid round 5: learned when the reveal ends (desk_accel_timing_due) */
    uint64_t enter_ns;   /* when the last scheduled copy asked (call_ns: when it started) */
    int timing_source;   /* 0 none, 1 kernel, 2 consecutive blanks */
    /* fx-deskmotion2: the start the last band plan was sized for (0: none);
     * desk_accel_copy_wait starts the visible steps there. */
    uint64_t band_start;
    /* fx-deskmotion2: the start the phase lock last asked for (0: none) and
     * the scheduler's wake lateness after it (the largest recent, decaying),
     * which the next start anticipates. */
    uint64_t lock_next, wake_late_ns;
    struct desktop *desktop;
    struct desk_accel_stats stats, reported;
};
static struct desk_accel_state *exa_owner; /* the manager being called (single UI thread) */
static void *exa_xalloc(size_t n)
{
    struct desk_accel_state *s=exa_owner;
    if (!s || n>sizeof(ExaOffscreenArea)) return NULL;
    for (unsigned i=0;i<DESK_EXA_AREAS;i++) if (!s->used[i]) { s->used[i]=1; return &s->pool[i]; }
    return NULL;
}
static void exa_xfree(void *p)
{
    struct desk_accel_state *s=exa_owner;
    if (!s || !p) return;
    unsigned i=(unsigned)((ExaOffscreenArea *)p-s->pool);
    if (i<DESK_EXA_AREAS) s->used[i]=0;
}
static struct desk_accel_state *state(struct desktop *d)
{
    if (!d->accel_state) {
        d->accel_state=calloc(1,sizeof(struct desk_accel_state));
        if (d->accel_state) {
            struct desk_frame_stats total; desk_stats_total(d,&total);
            d->accel_state->desktop=d;
            d->accel_state->flip_batch_reported=total.flip_batch;
            d->accel_state->flip_refused_reported=total.flip_batch_refused;
        }
    }
    return d->accel_state;
}
void desk_accel_stats(const struct desktop *d, struct desk_accel_stats *out)
{
    memset(out,0,sizeof(*out));
    if (!d->accel_state) return;
    *out=d->accel_state->stats;
    out->stale_boxes=d->accel_state->stale_count;
}

/* ---------------------------------------------------------------------
 * 1. Backends. */
const struct desk_accel_backend *desk_accel_select(const struct desktop *d)
{
    return d->accel && (d->accel_caps&1u) && !d->accel_lost && d->hw_cursor ? &desk_accel_engine : &desk_accel_software;
}

/* Engine: CIUKI_SYS_DISPLAY_ACCEL requests. The kernel's legacy requests
 * are synchronous (success proves the engine idle), so WaitMarker has
 * nothing more to wait for. Each request carries the display generation
 * and the off-screen epoch, as the compositor's own requests do. */
struct engine_ctx { struct desktop *d; uint32_t fg; int xdir, ydir, error; };
static struct engine_ctx engine_state;
static int engine_call(struct desktop *d, struct ciuki_accel_request *q)
{
    q->size=sizeof(*q); q->generation=d->accel_generation;
    if (q->operation==CIUKI_ACCEL_COPY || q->operation==CIUKI_ACCEL_WRITE) q->background=d->vram_epoch;
    uint64_t before=d->workload_trace && d->time_ns ? d->time_ns() : 0;
    int e=d->accel ? d->accel(d->display,q) : -ENOSYS;
    int saved=errno;
    DESK_TRACE(d,DT_CALL,1u+q->operation,before,d->time_ns ? d->time_ns() : 0);
    DESK_TRACE(d,DT_ACCEL,q->operation,q->rect.src_x,q->rect.src_y,q->rect.dst_x,q->rect.dst_y,
        q->rect.width,q->rect.height,q->colour,q->background,q->generation,e);
    errno=saved; return e;
}
static int engine_prepare_solid(void *ctx, uint32_t fg)
{
    struct desktop *d=ctx;
    if (!d->accel || !(d->accel_caps&1u)) return -EOPNOTSUPP;
    engine_state=(struct engine_ctx){d,fg,1,1,0};
    return 0;
}
static void engine_solid(void *ctx, int x1, int y1, int x2, int y2)
{
    struct desktop *d=ctx;
    if (engine_state.error || x2<=x1 || y2<=y1) return;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_FILL,.colour=engine_state.fg,
        .rect={x1,y1,x1,y1,(uint32_t)(x2-x1),(uint32_t)(y2-y1)}};
    engine_state.error=engine_call(d,&q);
}
static int engine_done(void *ctx) { (void)ctx; int e=engine_state.error; engine_state.error=0; return e; }
static int engine_prepare_copy(void *ctx, int xdir, int ydir)
{
    struct desktop *d=ctx;
    if (!d->accel || !(d->accel_caps&1u)) return -EOPNOTSUPP;
    engine_state=(struct engine_ctx){d,0,xdir,ydir,0};
    return 0;
}
/* The kernel's COPY chooses the direction from the overlap itself
 * (savage_ddx_copy: SavagePrepareCopy with dx>sx/dy>sy), as EXA's
 * exaCopyNtoN derives xdir/ydir from the same comparison. */
static void engine_copy(void *ctx, int sx, int sy, int dx, int dy, int w, int h)
{
    struct desktop *d=ctx;
    if (engine_state.error || w<=0 || h<=0) return;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,.rect={sx,sy,dx,dy,(uint32_t)w,(uint32_t)h}};
    engine_state.error=engine_call(d,&q);
}
static int engine_upload(void *ctx, int x, int y, int w, int h, const uint32_t *src, uint32_t pitch)
{
    struct desktop *d=ctx;
    if (w<=0 || h<=0) return 0;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_WRITE,
        .rect={0,0,x,y,(uint32_t)w,(uint32_t)h}};
    uintptr_t at=(uintptr_t)src;
    q.write.pixels_lo=(uint32_t)at; q.write.pixels_hi=(uint32_t)((uint64_t)at>>32);
    q.write.stride=pitch*4u; q.write.source_width=(uint32_t)w; q.write.source_height=(uint32_t)h;
    return engine_call(d,&q);
}
/* EXA's DownloadFromScreen is not registered by the Savage driver (#if 0 in
 * savage_exa.c): the server reads the framebuffer itself. The desktop never
 * reads the scanout back; its RAM frame is the reference. */
static int engine_download(void *ctx, int x, int y, int w, int h, uint32_t *dst, uint32_t pitch)
{ (void)ctx; (void)x; (void)y; (void)w; (void)h; (void)dst; (void)pitch; return -EOPNOTSUPP; }
static int engine_wait_marker(void *ctx) { (void)ctx; return 0; }
/* The retrace wait needs the fx-deskaccel abi.h: an SDK sysroot built before
 * it would silently drop the wait (the desktop compiles its SDK headers
 * first), so a stale sysroot is a build error, not a missing feature
 * (build_desktop.py also refuses an SDK whose abi.h differs). */
#if !defined(CIUKI_ACCEL_VBLANK) || !defined(CIUKI_ACCEL_FLIP)
#error "ciuki/abi.h lacks CIUKI_ACCEL_VBLANK/CIUKI_ACCEL_FLIP: the SDK sysroot is stale; rebuild the SDK (sdk/build_sdk.py)"
#endif
static int engine_vblank(void *ctx)
{
    struct desktop *d=ctx;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_VBLANK};
    return engine_call(d,&q);
}
const struct desk_accel_backend desk_accel_engine={
    "engine",engine_prepare_solid,engine_solid,engine_done,engine_prepare_copy,engine_copy,engine_done,
    engine_upload,engine_download,engine_wait_marker,engine_vblank};

/* Software: the same operations on a CPU surface, with EXA's semantics
 * (Solid takes x1,y1,x2,y2; Copy honours the prepared directions, which the
 * caller derives from the overlap as exaCopyNtoN does). */
static int surface_rect(const struct desk_accel_surface *s, int x, int y, int w, int h)
{ return x>=0 && y>=0 && w>=0 && h>=0 && (uint32_t)x+(uint32_t)w<=s->width && (uint32_t)y+(uint32_t)h<=s->height; }
static int soft_prepare_solid(void *ctx, uint32_t fg)
{ struct desk_accel_surface *s=ctx; s->fg=fg; s->error=0; return s->pixels ? 0 : -EOPNOTSUPP; }
static void soft_solid(void *ctx, int x1, int y1, int x2, int y2)
{
    struct desk_accel_surface *s=ctx;
    if (s->error) return;
    if (!surface_rect(s,x1,y1,x2-x1,y2-y1)) { s->error=-EINVAL; return; }
    for (int y=y1;y<y2;y++) for (int x=x1;x<x2;x++) s->pixels[(size_t)y*s->stride+(size_t)x]=s->fg;
}
static int soft_done(void *ctx) { struct desk_accel_surface *s=ctx; int e=s->error; s->error=0; return e; }
static int soft_prepare_copy(void *ctx, int xdir, int ydir)
{ struct desk_accel_surface *s=ctx; s->xdir=xdir; s->ydir=ydir; s->error=0; return s->pixels ? 0 : -EOPNOTSUPP; }
static void soft_copy(void *ctx, int sx, int sy, int dx, int dy, int w, int h)
{
    struct desk_accel_surface *s=ctx;
    if (s->error) return;
    if (!surface_rect(s,sx,sy,w,h) || !surface_rect(s,dx,dy,w,h)) { s->error=-EINVAL; return; }
    for (int n=0;n<h;n++) {
        int row=s->ydir<0 ? h-1-n : n;
        uint32_t *to=s->pixels+(size_t)(dy+row)*s->stride+(size_t)dx;
        const uint32_t *from=s->pixels+(size_t)(sy+row)*s->stride+(size_t)sx;
        if (s->xdir<0) for (int x=w-1;x>=0;x--) to[x]=from[x];
        else for (int x=0;x<w;x++) to[x]=from[x];
    }
}
static int soft_upload(void *ctx, int x, int y, int w, int h, const uint32_t *src, uint32_t pitch)
{
    struct desk_accel_surface *s=ctx;
    if (!surface_rect(s,x,y,w,h) || (h && !src)) return -EINVAL;
    for (int n=0;n<h;n++) memcpy(s->pixels+(size_t)(y+n)*s->stride+(size_t)x,src+(size_t)n*pitch,(size_t)w*4);
    return 0;
}
static int soft_download(void *ctx, int x, int y, int w, int h, uint32_t *dst, uint32_t pitch)
{
    struct desk_accel_surface *s=ctx;
    if (!surface_rect(s,x,y,w,h) || (h && !dst)) return -EINVAL;
    for (int n=0;n<h;n++) memcpy(dst+(size_t)n*pitch,s->pixels+(size_t)(y+n)*s->stride+(size_t)x,(size_t)w*4);
    return 0;
}
static int soft_wait_marker(void *ctx) { (void)ctx; return 0; }
const struct desk_accel_backend desk_accel_software={
    "software",soft_prepare_solid,soft_solid,soft_done,soft_prepare_copy,soft_copy,soft_done,
    soft_upload,soft_download,soft_wait_marker,NULL};

/* ---------------------------------------------------------------------
 * 2. Lazy RAM frame. Stale boxes are disjoint; a list that would overflow
 * collapses to its covering box (a superset only costs extra composition). */
static int box_cut(struct desk_box a, struct desk_box b, struct desk_box out[4])
{
    struct desk_box i;
    if (!desk_intersect(a,b,&i)) { out[0]=a; return 1; }
    int n=0;
    if (i.y>a.y) out[n++]=(struct desk_box){a.x,a.y,a.w,i.y-a.y};
    if (i.y+i.h<a.y+a.h) out[n++]=(struct desk_box){a.x,i.y+i.h,a.w,a.y+a.h-i.y-i.h};
    if (i.x>a.x) out[n++]=(struct desk_box){a.x,i.y,i.x-a.x,i.h};
    if (i.x+i.w<a.x+a.w) out[n++]=(struct desk_box){i.x+i.w,i.y,a.x+a.w-i.x-i.w,i.h};
    return n;
}
static void stale_collapse(struct desk_accel_state *s)
{
    if (!s->stale_count) return;
    struct desk_box all=s->stale[0];
    for (unsigned i=1;i<s->stale_count;i++) {
        struct desk_box b=s->stale[i];
        int x2=all.x+all.w>b.x+b.w ? all.x+all.w : b.x+b.w, y2=all.y+all.h>b.y+b.h ? all.y+all.h : b.y+b.h;
        if (b.x<all.x) all.x=b.x;
        if (b.y<all.y) all.y=b.y;
        all.w=x2-all.x; all.h=y2-all.y;
    }
    s->stale[0]=all; s->stale_count=1;
}
/* Remove `b` from the stale set. On overflow a box is kept whole. */
static void stale_remove(struct desk_accel_state *s, struct desk_box b)
{
    struct desk_box next[DESK_ACCEL_STALE_MAX]; unsigned n=0;
    for (unsigned i=0;i<s->stale_count;i++) {
        struct desk_box parts[4]; int k=box_cut(s->stale[i],b,parts);
        if (n+(unsigned)k+(s->stale_count-i-1)>DESK_ACCEL_STALE_MAX) { next[n++]=s->stale[i]; continue; }
        for (int j=0;j<k;j++) next[n++]=parts[j];
    }
    memcpy(s->stale,next,n*sizeof(*next)); s->stale_count=n;
}
int desk_accel_lazy_move(struct desktop *d)
{
    struct desk_box access[2];
    if (desk_accel_lazy_disabled || desk_accel_select(d)!=&desk_accel_engine || !d->scanout_valid ||
        !d->frame_valid || d->saver_active || (desk_access_overlay && desk_access_overlay(d,access))) return 0;
    struct desk_accel_state *s=state(d);
    if (!s) return 0;
    s->stats.lazy_moves++;
    return 1;
}
void desk_accel_stale_add(struct desktop *d, struct desk_box b)
{
    struct desk_accel_state *s=state(d);
    struct desk_box clipped;
    if (!s || !desk_intersect(b,(struct desk_box){0,0,(int)d->width,(int)d->height},&clipped)) return;
    stale_remove(s,clipped);
    if (s->stale_count==DESK_ACCEL_STALE_MAX) stale_collapse(s);
    if (s->stale_count==1 && s->stale[0].w>0) {
        /* A collapsed covering box may already contain it. */
        struct desk_box i;
        if (desk_intersect(s->stale[0],clipped,&i) && i.w==clipped.w && i.h==clipped.h) goto counted;
    }
    s->stale[s->stale_count++]=clipped;
counted:
    s->stats.lazy_bytes+=(uint64_t)clipped.w*clipped.h*4;
    s->stale_ns=d->time_ns ? d->time_ns() : d->now_ns;
}
void desk_accel_fresh(struct desktop *d, struct desk_box b)
{
    struct desk_accel_state *s=d->accel_state;
    if (s && s->stale_count) stale_remove(s,b);
}
int desk_accel_record_line(struct desktop *d, char *line, size_t size)
{
    struct desk_accel_state *s=d->accel_state;
    if (!s) return 0;
    const struct desk_accel_stats *a=&s->stats, *b=&s->reported;
    struct desk_frame_stats total; desk_stats_total(d,&total);   /* fx-endtask */
    int n=snprintf(line,size,"[desktop] deskaccel be=%s moves=%llu saved_kib=%llu settled_px=%llu idle_px=%llu stale=%u "
        "vbl=%s waits=%llu late=%llu wait_us=%llu verr=%llu refresh_us=%llu areas=%llu evicted=%llu nofit=%llu "
        "bands=%llu band_steps=%llu band_nofit=%llu flips=%llu fwait_us=%llu fsync_kpx=%llu ferr=%llu page=%u rate_ns_kpx=%llu "
        "fbatch=%llu fbref=%llu timing=%s vtotal=%u vsync=%u now=%llu spin_us=%llu anchor=%llu single=%llu split=%llu "
        "band_late=%llu\n",
        desk_accel_select(d)->name,(unsigned long long)(a->lazy_moves-b->lazy_moves),
        (unsigned long long)((a->lazy_bytes-b->lazy_bytes)/1024),(unsigned long long)(a->settled_px-b->settled_px),
        (unsigned long long)(a->idle_px-b->idle_px),s->stale_count,s->vblank_off ? "off" : "on",
        (unsigned long long)(a->vblank_waits-b->vblank_waits),(unsigned long long)(a->vblank_late-b->vblank_late),
        (unsigned long long)(a->vblank_wait_us-b->vblank_wait_us),(unsigned long long)(a->vblank_errors-b->vblank_errors),
        (unsigned long long)(s->period_ns/1000),(unsigned long long)(a->areas_allocated-b->areas_allocated),
        (unsigned long long)(a->areas_evicted-b->areas_evicted),(unsigned long long)(a->place_failures-b->place_failures),
        (unsigned long long)(a->band_moves-b->band_moves),(unsigned long long)(a->band_steps-b->band_steps),
        (unsigned long long)(a->band_nofit-b->band_nofit),(unsigned long long)(a->flips-b->flips),
        (unsigned long long)(a->flip_wait_us-b->flip_wait_us),(unsigned long long)((a->flip_sync_px-b->flip_sync_px)/1024),
        (unsigned long long)(a->flip_errors-b->flip_errors),s->page ? (unsigned)(s->page->offset/s->row_bytes) : 0u,
        (unsigned long long)s->rate_ns_kpx,(unsigned long long)(total.flip_batch-s->flip_batch_reported),
        (unsigned long long)(total.flip_batch_refused-s->flip_refused_reported),
        s->timing_source==1 ? "kernel" : s->timing_source==2 ? "blanks" : "none",s->vtotal,s->vsync,
        (unsigned long long)(a->beam_now-b->beam_now),(unsigned long long)((a->beam_spin_ns-b->beam_spin_ns)/1000),
        (unsigned long long)(a->anchor_waits-b->anchor_waits),(unsigned long long)(a->beam_single-b->beam_single),
        (unsigned long long)(a->band_split-b->band_split),(unsigned long long)(a->band_late-b->band_late));
    s->reported=s->stats;
    s->flip_batch_reported=total.flip_batch; s->flip_refused_reported=total.flip_batch_refused;
    return n>0 && (size_t)n<size ? n : 0;
}
unsigned desk_accel_stale_boxes(const struct desktop *d, struct desk_box *out, unsigned max)
{
    const struct desk_accel_state *s=d->accel_state;
    unsigned n=s ? s->stale_count : 0;
    for (unsigned i=0;i<n && i<max;i++) out[i]=s->stale[i];
    return n;
}
int desk_accel_stale_hit(const struct desktop *d, struct desk_box b)
{
    const struct desk_accel_state *s=d->accel_state; struct desk_box i;
    for (unsigned k=0;s && k<s->stale_count;k++) if (desk_intersect(s->stale[k],b,&i)) return 1;
    return 0;
}
void desk_accel_settle_all(struct desktop *d)
{
    struct desk_accel_state *s=d->accel_state;
    if (!s || !s->stale_count) return;
    for (unsigned i=0;i<s->stale_count;i++) {
        desk_damage_add(&d->damage,s->stale[i],d->width,d->height);
        s->stats.settled_px+=(uint64_t)s->stale[i].w*s->stale[i].h;
    }
    s->stale_count=0; d->direct_settling=1;
}
/* Frame start: the RAM frame is read where the frame presents RAM rows it
 * did not compose (present_damage), by a software move or pointer, by the
 * Magnifier, and by the plans that compare RAM with the scanout (scroll,
 * old-pixel commands: direct_settling turns them off for the frame). */
void desk_accel_settle(struct desktop *d)
{
    struct desk_accel_state *s=d->accel_state;
    if (!s || !s->stale_count) return;
    struct desk_box access[2];
    /* fx-picfreeze round 3: a CPU frame (restore_cpu_frame) moves in RAM
     * (compositor.c engine_copy): the stale rows are recomposed first.
     * fx-gldemo2: that includes a frame beside another process's 3D claim
     * (compositor.c engine_busy_frame). */
    int engine_move=d->accel && (d->accel_caps&1u) && d->hw_cursor && d->scanout_valid && !d->restore_cpu_frame;
    int soft_pointer=!d->hw_cursor && !d->hw_cursor_shown;
    if (desk_accel_lazy_disabled || !d->frame_valid || !d->scanout_valid || soft_pointer || d->saver_active ||
        (d->copy_pending && !engine_move) || (desk_access_overlay && desk_access_overlay(d,access))) {
        desk_accel_settle_all(d); return;
    }
    for (unsigned j=0;j<d->present_damage.count;j++) {
        struct desk_box p=d->present_damage.boxes[j];
        for (unsigned i=0;i<s->stale_count;) {
            struct desk_box hit;
            if (!desk_intersect(s->stale[i],p,&hit)) { i++; continue; }
            desk_damage_add(&d->damage,hit,d->width,d->height);
            s->stats.settled_px+=(uint64_t)hit.w*hit.h;
            stale_remove(s,hit); i=0;
        }
    }
    /* The scroll plan reads the RAM frame inside the content box of a window
     * the damage touches; old-pixel commands read the damaged boxes. While
     * stale rows lie there, neither runs this frame (the damage itself is
     * composed, so the next frame finds RAM current). */
    for (unsigned j=0;j<d->damage.count && s->stale_count;j++) {
        struct desk_box b=d->damage.boxes[j], hit;
        if (desk_accel_stale_hit(d,b)) { d->direct_settling=1; return; }
        for (int i=0;i<DESK_CLIENTS;i++) {
            const struct desk_client *c=&d->clients[i];
            if (!c->window || !c->pixels) continue;
            struct desk_box content=desk_content(c);
            if (desk_intersect(content,b,&hit) && desk_accel_stale_hit(d,content)) { d->direct_settling=1; return; }
        }
    }
}
/* Idle: after DESK_ACCEL_IDLE_NS without a new stale box (the drag ended),
 * hand the compositor one bounded slice to recompose in RAM. The scanout
 * already shows exactly those pixels, so nothing is presented. */
int desk_accel_idle(struct desktop *d, uint64_t now, struct desk_box *slice)
{
    struct desk_accel_state *s=d->accel_state;
    if (!s || !s->stale_count || !d->frame_valid || !d->scanout_valid || d->saver_active || d->power.state ||
        d->copy_pending || d->damage.count || d->move_damage.count || d->present_damage.count ||
        d->cursor_valid || !d->hw_cursor || d->drag>=0 || now<s->stale_ns+DESK_ACCEL_IDLE_NS) return 0;
    struct desk_box b=s->stale[s->stale_count-1];
    uint32_t rows=b.w>0 ? DESK_ACCEL_IDLE_PX/(uint32_t)b.w : 1;
    if (!rows) rows=1;
    if ((uint32_t)b.h>rows) b.h=(int)rows;
    *slice=b;
    s->stats.idle_px+=(uint64_t)b.w*b.h;
    return 1;
}
static uint64_t clock_ns(const struct desktop *d) { return d->time_ns ? d->time_ns() : d->now_ns; }
static void blank_seen(struct desk_accel_state *, uint64_t call, uint64_t now);
static void offscreen_sync(struct desktop *, struct desk_accel_state *);
static uint32_t band_area(struct desktop *, struct desk_accel_state *, uint32_t rows);
/* fx-deskaccel round 6: the refresh, asked once per display generation
 * (CIUKI_ACCEL_REFRESH: the kernel times two retrace starts of the running
 * CRTC at the first query and reads the vertical total and sync start from
 * the CRTC registers). T23 a92b2aa0 cp-1249: refresh_us=0 on every drag
 * record, because the period was learned only from two consecutive retrace
 * waits 11.7-18.2 ms apart and 30 fps frames never waited twice in a row: the
 * phase lock never engaged and every move waited a random part of a refresh. */
static void timing_ensure(struct desktop *d, struct desk_accel_state *s)
{
    if (s->timing_generation==d->accel_generation+1u) return;
    s->timing_generation=d->accel_generation+1u;
    /* A new mode: its own refresh and phase (the next retrace wait anchors it). */
    s->vtotal=s->vsync=0; s->period_ns=0; s->blank_ns=s->blank_prev_ns=0; s->timing_source=0;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_REFRESH,.colour=CIUKI_REFRESH_PERIOD};
    int us=engine_call(d,&q);
    if (us==-EBUSY || us==-EAGAIN || us==-EINTR) { s->timing_generation=0; return; }   /* asked again next move */
    if (us<5000 || us>50000) return;   /* 200-20 Hz, as fbdev.c FLIP_PERIOD_MIN/MAX_US */
    s->period_ns=(uint64_t)us*1000u; s->stats.refresh_ns=s->period_ns; s->timing_source=1;
    q.operation=CIUKI_ACCEL_REFRESH; q.colour=CIUKI_REFRESH_LINES;
    int lines=engine_call(d,&q);
    uint32_t total=lines>0 ? (uint32_t)lines>>16 : 0, sync=lines>0 ? (uint32_t)lines&0xffffu : 0;
    if (total>d->height && sync>=d->height && sync<total) { s->vtotal=total; s->vsync=sync; }
}
/* The beam (VESA/VGA CRTC model): a vertical retrace starts at the sync
 * start line, scan line 0 follows (total - sync start) lines later, line r
 * r lines after that. Without the CRTC lines: the round-2 model (blank 5 %
 * of the period, ending at line 0). */
struct beam { uint64_t period, anchor, first; uint32_t total; };
static int beam_model(const struct desktop *d, const struct desk_accel_state *s, struct beam *b)
{
    if (!s->period_ns || !s->blank_ns || !d->height) return 0;
    uint32_t total=s->vtotal, sync=s->vsync;
    if (!total) { total=d->height*20u/19u+1u; sync=d->height; }
    b->period=s->period_ns; b->anchor=s->blank_ns; b->total=total;
    b->first=(uint64_t)(total-sync)*b->period/total;
    return 1;
}
static uint64_t beam_phase(const struct beam *b, uint64_t t)
{ return t>=b->anchor ? (t-b->anchor)%b->period : b->period-1-(b->anchor-t-1)%b->period; }
/* The next time >= t the beam scans visible row r. */
static uint64_t beam_scan(const struct beam *b, uint64_t t, int r)
{
    uint64_t o=b->first+(uint64_t)(r>0 ? r : 0)*b->period/b->total, phase=beam_phase(b,t);
    return phase<=o ? t+(o-phase) : t+(b->period-phase)+o;
}
/* The next retrace start at or after t. */
static uint64_t beam_retrace(const struct beam *b, uint64_t t)
{ uint64_t phase=beam_phase(b,t); return phase ? t+b->period-phase : t; }
#define DESK_ACCEL_BEAM_MARGIN_NS 300000ull   /* issue latency, engine start, an SMI */
/* The earliest time >= now at which a copy of rows [top, bottom) whose front
 * first reaches row `top` after `need` ns keeps ahead of the beam: the beam
 * is not inside the rows (it scans `top` before `bottom - 1`) and reaches
 * `top` only after the front. A copy written bottom-up reaches `top` last
 * (need: the whole copy); a top-down copy faster than the beam, with its
 * first row (the front then stays ahead). Tried now and once the beam has
 * left the rows; UINT64_MAX when even that window is too short. */
static uint64_t beam_start(const struct beam *b, uint64_t now, int top, int bottom, uint64_t need)
{
    uint64_t c=now;
    for (int i=0;i<2;i++) {
        uint64_t t_top=beam_scan(b,c,top), t_bottom=beam_scan(b,c,bottom-1);
        if (t_top<=t_bottom && c+need+DESK_ACCEL_BEAM_MARGIN_NS<=t_top) return c;
        c=t_bottom+b->period/b->total;   /* the beam has just left the rows */
    }
    return UINT64_MAX;
}
static uint64_t engine_ns(const struct desk_accel_state *s, uint64_t px)
{ return (s->rate_ns_kpx ? s->rate_ns_kpx : DESK_ACCEL_RATE_GUESS)*px/1024u; }
static void kernel_vblank(struct desktop *d, struct desk_accel_state *s)
{
    uint64_t call=clock_ns(d);
    int e=desk_accel_engine.vblank(d);
    if (e>=0) {
        s->stats.vblank_waits++; s->stats.vblank_wait_us+=(uint64_t)e;
        blank_seen(s,call,clock_ns(d));
        return;
    }
    /* Not offered by this driver/kernel: never asked again for this display. */
    if (e==-EOPNOTSUPP || e==-ENOSYS || e==-EINVAL) s->vblank_off=1;
    else s->stats.vblank_errors++;
}
void desk_accel_vblank(struct desktop *d, int top)
{
    struct desk_accel_state *s=state(d);
    if (!s || s->vblank_off || desk_accel_select(d)!=&desk_accel_engine || !desk_accel_engine.vblank) return;
    uint64_t call=clock_ns(d);
    if (s->blank_ns && s->period_ns && call>s->blank_ns && top>0 && d->height) {
        /* A frame woken just after a blank (scheduler lateness) would wait a
         * whole refresh for the next one. While the beam is still above the
         * first row the copy writes, a top-down copy (faster than the beam)
         * stays ahead of it, so it starts now. The beam row is estimated as
         * if the blank took no time (an overestimate: conservative). */
        uint64_t phase=(call-s->blank_ns)%s->period_ns;
        uint64_t beam=phase*d->height/s->period_ns;
        if (phase<DESK_ACCEL_LATE_NS && beam<(uint64_t)top) {
            s->stats.vblank_late++; s->call_ns=call; s->blank_frame=2; return;
        }
    }
    kernel_vblank(d,s);
}
/* Establish a first retrace anchor before playback. Without an anchor a
 * first concurrent move can spend almost a refresh in VerticalRetraceWait
 * and still owe its engine marker. The wait remains real click/preparation
 * latency, rather than consuming a moving frame's work allowance. */
void desk_accel_prepare_timing(struct desktop *d)
{
    if (!d->time_ns || !d->hw_cursor || !d->accel || !(d->accel_caps&1u)) return;
    struct desk_accel_state *s=state(d);
    if (!s || s->blank_ns || s->vblank_off || desk_accel_select(d)!=&desk_accel_engine || !desk_accel_engine.vblank) return;
    timing_ensure(d,s);
    kernel_vblank(d,s);
}
/* fx-deskaccel round 6 (accel_backend.h): the move copy's wait, scheduled
 * against the beam instead of always waiting for the next retrace. */
void desk_accel_copy_wait(struct desktop *d, int top, int bottom, uint64_t lead_px)
{
    struct desk_accel_state *s=state(d);
    if (!s || s->vblank_off || desk_accel_select(d)!=&desk_accel_engine || !desk_accel_engine.vblank) return;
    timing_ensure(d,s);
    struct beam b;
    if (bottom<=top || !beam_model(d,s,&b)) { desk_accel_vblank(d,top); return; }   /* the round-2 wait */
    uint64_t planned=s->band_start; s->band_start=0;
    if (planned) {
        /* fx-deskmotion2: a band plan sized against the beam for this start
         * (desk_accel_band_plan): wait for it, never re-anchor in between. */
        uint64_t now=clock_ns(d), entered=now;
        if (planned<=now) s->stats.beam_now++;
        else {
            if (desk_accel_spin_hook) desk_accel_spin_hook(d,planned);
            else if (d->time_ns) while (clock_ns(d)<planned) {}
            s->stats.beam_spin_ns+=clock_ns(d)-now;
        }
        s->call_ns=clock_ns(d); s->enter_ns=entered; s->blank_frame=4;
        return;
    }
    uint64_t now=clock_ns(d), entered=now, need=engine_ns(s,lead_px), start=beam_start(&b,now,top,bottom,need);
    if (start==UINT64_MAX) { desk_accel_vblank(d,top); return; }   /* no window: at the retrace, as before */
    uint64_t retrace=beam_retrace(&b,now);
    /* The kernel's retrace wait re-anchors the phase: taken when a retrace
     * comes before the planned start anyway, or when the anchor is old, the
     * retrace is near and the copy still fits when started right at it (the
     * clock and the dot clock drift apart). */
    if (retrace<=start || (now-s->blank_ns>DESK_ACCEL_ANCHOR_AGE_NS && retrace-now<=DESK_ACCEL_ANCHOR_WAIT_NS &&
                           beam_start(&b,retrace,top,bottom,need)==retrace)) {
        if (retrace>start) s->stats.anchor_waits++;
        kernel_vblank(d,s);
        if (s->vblank_off || !beam_model(d,s,&b)) return;
        now=clock_ns(d); start=beam_start(&b,now,top,bottom,need);
        if (start==UINT64_MAX) start=now;   /* just after the retrace: as the round-2 wait */
    }
    if (start<=now) s->stats.beam_now++;
    else {
        /* At most the time the beam takes to cross the rows: never a whole
         * refresh. The desktop's input was read before the frame started. */
        uint64_t from=now;
        if (desk_accel_spin_hook) desk_accel_spin_hook(d,start);
        else if (d->time_ns) while ((now=clock_ns(d))<start) {}
        s->stats.beam_spin_ns+=clock_ns(d)-from;
    }
    s->call_ns=clock_ns(d); s->enter_ns=entered; s->blank_frame=4;
}
static void blank_seen(struct desk_accel_state *s, uint64_t call, uint64_t now)
{
    if (s->blank_ns && now>s->blank_ns) {
        uint64_t gap=now-s->blank_ns;
        if (s->period_ns && s->timing_source==1) {
            /* fx-deskaccel round 6: any later retrace refines the kernel's
             * period: n refreshes since the anchor, accepted within 1/8 of
             * one (a skipped retrace or an SMI otherwise). */
            uint64_t n=(gap+s->period_ns/2)/s->period_ns;
            if (n>=1 && n<=600) {
                uint64_t expect=n*s->period_ns, off=gap>expect ? gap-expect : expect-gap;
                if (off<s->period_ns/8) s->period_ns=(s->period_ns*7+gap/n)/8;
            }
        } else if (gap>=11700000ull && gap<=18200000ull) {
            s->period_ns=s->period_ns ? (s->period_ns*7+gap)/8 : gap;
            s->timing_source=2;
        }
    }
    s->blank_prev_ns=s->blank_ns; s->blank_ns=now; s->call_ns=call; s->blank_frame=1;
    s->stats.refresh_ns=s->period_ns;
}
/* fx-animsmooth (compositor.c animation_frame): every wait of the frame
 * paths on the display so far: the kernel's retrace waits, the beam waits on
 * the clock and the flips' waits, in ns. */
uint64_t desk_accel_waited_ns(const struct desktop *d)
{
    const struct desk_accel_state *s=d->accel_state;
    return s ? s->stats.vblank_wait_us*1000ull+s->stats.beam_spin_ns+s->stats.flip_wait_us*1000ull : 0;
}
void desk_accel_engine_rate(struct desktop *d, uint64_t ns, uint64_t px)
{
    struct desk_accel_state *s=state(d);
    if (!s || px<4096 || !ns) return;
    uint64_t sample=ns*1024u/px;
    s->rate_ns_kpx=s->rate_ns_kpx ? (s->rate_ns_kpx*3+sample)/4 : sample;
}
int desk_accel_flip_wanted(struct desktop *d, int width, int height)
{
    struct desk_accel_state *s=state(d);
    if (!s || s->flip_off || desk_accel_flip_mode<0 || desk_accel_select(d)!=&desk_accel_engine || width<=0) return 0;
    if (desk_accel_flip_mode>0) return 2;
    /* No move timed yet: one timed engine copy of DESK_ACCEL_CALIBRATE_ROWS
     * screen rows inside the staging rows (video memory the display never
     * shows), so the first move already knows whether bands keep ahead of
     * the beam. Without room for it: flip when page 1 fits as it is, and
     * time the flip frame's copies. */
    if (!s->rate_ns_kpx) {
        uint32_t stage=band_area(d,s,2u*DESK_ACCEL_CALIBRATE_ROWS);
        if (stage!=UINT32_MAX) {
            struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,.rect={0,(int32_t)stage,0,
                (int32_t)(stage+DESK_ACCEL_CALIBRATE_ROWS),d->width,DESK_ACCEL_CALIBRATE_ROWS}};
            uint64_t start=clock_ns(d);
            if (!engine_call(d,&q)) {
                desk_accel_engine_rate(d,clock_ns(d)-start,(uint64_t)d->width*DESK_ACCEL_CALIBRATE_ROWS);
                s->stats.calibrations++;
            }
        }
    }
    if (!s->rate_ns_kpx) return 1;
    if (!d->height) return 0;
    /* One row of the moved window against one scan line of the visible
     * part of the refresh (blanking taken as 5 %). Within 10 % of the beam
     * the bands no longer stay ahead of it (beam model: 69 of 171 frames
     * torn at 20 ns/pixel for a 1000-pixel row against 20.7 us lines). */
    uint64_t period=s->period_ns ? s->period_ns : DESK_FRAME_NS;
    uint64_t row_ns=s->rate_ns_kpx*(uint64_t)width/1024u, line_ns=period*95u/100u/d->height;
    if (row_ns*10u>=line_ns*9u) return 2;
    /* fx-deskaccel round 6: a window three quarters of the screen tall or
     * more cannot be copied whole ahead of the beam, and its bands copy the
     * stashed rows twice: it flips when page 1 fits as it is (1: never in
     * place of the wallpaper's area). */
    return height>0 && (uint64_t)height*4u>=(uint64_t)d->height*3u ? 1 : 0;
}
static void page_save(ScreenPtr screen, ExaOffscreenArea *area)
{
    struct desk_accel_state *s=screen->owner;
    if (s->page==area) s->page=NULL;
}
uint32_t desk_accel_page(struct desktop *d, int want)
{
    struct desk_accel_state *s=state(d);
    if (!s) return UINT32_MAX;
    offscreen_sync(d,s);
    if (!want) {
        if (s->page && s->exa_ready) { exa_owner=s; exaOffscreenFree(&s->screen,s->page); exa_owner=NULL; }
        s->page=NULL;
        return UINT32_MAX;
    }
    if (!s->exa_ready || !d->height) return UINT32_MAX;
    if (s->page) return (uint32_t)s->page->offset/s->row_bytes;
    int size=(int)(d->height*s->row_bytes), align=(int)(DESK_ACCEL_PAGE_ALIGN*s->row_bytes);
    exa_owner=s;
    /* Locked: never kicked out for a cache; EXA evicts removable window
     * caches and the band staging rows to make room. */
    ExaOffscreenArea *a=exaOffscreenAlloc(&s->screen,size,align,TRUE,page_save,NULL);
    if (!a && s->area[0] && want>1) {
        /* The wallpaper's locked area gives way: tearing-free moves come
         * first (owner, fx-deskaccel); exposures then upload the wallpaper
         * until the page is released and the wallpaper is placed again. */
        exaOffscreenFree(&s->screen,s->area[0]); s->area[0]=NULL;
        free(d->vram[0].shadow); memset(&d->vram[0],0,sizeof(d->vram[0]));
        s->stats.areas_evicted++; s->stats.page_wallpaper++;
        a=exaOffscreenAlloc(&s->screen,size,align,TRUE,page_save,NULL);
    }
    exa_owner=NULL;
    if (!a) { s->stats.page_nofit++; return UINT32_MAX; }
    s->page=a; s->stats.areas_allocated++;
    return (uint32_t)a->offset/s->row_bytes;
}
int desk_accel_flip(struct desktop *d, uint32_t row, uint64_t sync_px)
{
    struct desk_accel_state *s=state(d);
    if (!s || s->flip_off) return -EOPNOTSUPP;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_FLIP,.background=d->vram_epoch,
        .rect={0,0,0,(int32_t)row,d->width,d->height}};
    uint64_t call=clock_ns(d);
    int e=engine_call(d,&q);
    if (e>=0) {
        s->stats.flips++; s->stats.flip_wait_us+=(uint64_t)e; s->stats.flip_sync_px+=sync_px;
        blank_seen(s,call,clock_ns(d));
        s->blank_frame=3;   /* the phase lock keeps a wider margin: a missed blank costs a refresh */
        return 0;
    }
    if (e==-EOPNOTSUPP || e==-ENOSYS) s->flip_off=1;
    else s->stats.flip_errors++;
    return e;
}
int desk_accel_flip_probe(struct desktop *d)
{
    struct desk_accel_state *s=state(d);
    if (!s || s->flip_off) return 0;
    if (!s->flip_known && desk_accel_flip(d,0,0)>=0) s->flip_known=1;
    return s->flip_known;
}
uint64_t desk_accel_frame_deadline(struct desktop *d, uint64_t frame_begin, uint64_t frame_end, uint64_t deadline)
{
    struct desk_accel_state *s=d->accel_state;
    if (!s || !s->blank_frame) return deadline;
    int late=s->blank_frame==2, flipped=s->blank_frame==3, beam=s->blank_frame==4; s->blank_frame=0;
    struct beam b;
    /* fx-deskmotion2 (T23 model, 1000x640 drag at 3,000 px/s: a frame woken
     * 1 ms after its retrace found the beam in the window's first rows, and
     * the move waited 14 ms for it to leave them, a dropped frame): how late
     * this frame started after the start the lock asked for. */
    uint64_t asked=s->lock_next; s->lock_next=0;
    if (asked && frame_begin>=asked && frame_begin-asked<DESK_FRAME_NS) {
        uint64_t seen=frame_begin-asked;
        s->wake_late_ns=seen>s->wake_late_ns ? seen : s->wake_late_ns-s->wake_late_ns/16u;
        if (s->wake_late_ns>DESK_ACCEL_WAKE_LATE_MAX_NS) s->wake_late_ns=DESK_ACCEL_WAKE_LATE_MAX_NS;
    }
    if (beam && s->call_ns>=frame_begin && beam_model(d,s,&b)) {
        /* fx-deskaccel round 6: the copy started at call_ns, without a wait
         * or after a short one. The next frame's copy goes to just before
         * the retrace that follows at least half a refresh later (one copy a
         * refresh, the beam then in the blank: the most time before it scans
         * any window row), its start that much earlier than the copy
         * (this frame's start-to-copy time plus 1 ms). */
        uint64_t lead=(s->enter_ns>=frame_begin ? s->enter_ns-frame_begin : 0)+1000000ull;   /* the wait excluded */
        lead+=s->wake_late_ns;   /* fx-deskmotion2: woken that late, still before the retrace */
        if (lead>=b.period) return deadline;
        uint64_t retrace=beam_retrace(&b,s->call_ns+b.period/2);
        uint64_t next=retrace-lead;
        if (next<frame_end) next=frame_end;
        if (next>deadline+b.period) return deadline;
        s->lock_next=next;
        return next;
    }
    if (beam) return deadline;
    if (s->call_ns<frame_begin || (!late && s->blank_ns<s->call_ns)) return deadline;
    uint64_t period=s->period_ns ? s->period_ns : DESK_FRAME_NS;
    /* fx-deskaccel round 3: a flip frame's wait ends it, so the whole frame
     * must fit before the blank; 3 ms covers the scheduler's lateness (the
     * host model wakes 0-2 ms late), 1 ms otherwise. */
    uint64_t lead=(s->call_ns-frame_begin)+(flipped ? 3000000ull : 1000000ull);
    if (lead>=period) return deadline;
    /* The blank this frame used: the one waited for, or (late) the
     * predicted one just before the call. */
    uint64_t blank=late ? s->call_ns-(s->call_ns-s->blank_ns)%period : s->blank_ns;
    uint64_t next=blank+period-lead;
    /* Never earlier than the frame's end, never later than one slot past
     * the ordinary deadline (the compositor's rate cap still applies). */
    if (next<frame_end) next=frame_end;
    if (next>deadline+period) return deadline;
    return next;
}

/* ---------------------------------------------------------------------
 * 3. Off-screen manager over [vram_first, vram_end) of the current epoch. */
static void exa_fini(struct desk_accel_state *s)
{
    if (!s->exa_ready) return;
    exa_owner=s;
    ExaOffscreenFini(&s->screen);
    exa_owner=NULL;
    memset(s->area,0,sizeof(s->area)); memset(s->used,0,sizeof(s->used));
    s->band=NULL; s->page=NULL; s->exa_ready=0;
}
static void offscreen_sync(struct desktop *d, struct desk_accel_state *s)
{
    uint32_t row_bytes=d->width*4u;
    if (s->exa_ready && s->first==d->vram_first && s->end==d->vram_end && s->epoch==d->vram_epoch && s->row_bytes==row_bytes) return;
    exa_fini(s);
    s->first=d->vram_first; s->end=d->vram_end; s->epoch=d->vram_epoch; s->row_bytes=row_bytes; s->vblank_off=0;
    s->flip_off=s->flip_known=0;
    if (s->end<=s->first || !row_bytes || (uint64_t)s->end*row_bytes>INT_MAX) return;
    s->screen.owner=s; s->screen.priv.info=&s->screen.info;
    s->screen.info=(struct desk_exa_info){.offScreenBase=(unsigned long)s->first*row_bytes,
        .memorySize=(unsigned long)s->end*row_bytes};
    exa_owner=s;
    s->exa_ready=exaOffscreenInit(&s->screen)==TRUE;
    exa_owner=NULL;
}
void desk_accel_offscreen_reset(struct desktop *d)
{
    struct desk_accel_state *s=state(d);
    if (!s) return;
    offscreen_sync(d,s);
    /* fx-deskaccel round 6: the refresh is learned with the mode (the first
     * frame of a display generation), not at the first drag. fx-animfluid
     * round 5: except during the reveal out of LOGON's screen, whose strips are
     * CPU presents: the kernel's first query times two retrace starts (up to two
     * refreshes, trial boot 57 "[display] refresh ... source=retrace" inside the
     * reveal); it is asked when the reveal ends (desk_accel_timing_due). */
    if (desk_accel_select(d)==&desk_accel_engine && !s->vblank_off) {
        if (d->reveal.armed==1 || d->reveal.armed<0) s->timing_deferred=1;   /* armed<0: a LOGON session before its first frame */
        else timing_ensure(d,s);
    }
}
void desk_accel_timing_due(struct desktop *d)
{
    struct desk_accel_state *s=state(d);
    if (!s || !s->timing_deferred) return;
    s->timing_deferred=0;
    if (desk_accel_select(d)==&desk_accel_engine && !s->vblank_off) timing_ensure(d,s);
}
/* EXA calls an area's save procedure when it kicks the area out: the cache
 * entry of that slot is dropped (the compositor re-creates it later). */
static void slot_save(ScreenPtr screen, ExaOffscreenArea *area)
{
    struct desk_accel_state *s=screen->owner; struct desktop *d=s->desktop;
    int slot=(int)(uintptr_t)area->privData-1;
    if (slot<0 || slot>=DESK_VRAM_ENTRIES) return;
    DESK_TRACE(d,DT_ALLOCATION,0,slot,area->offset,area->size,d->vram_epoch);
    free(d->vram[slot].shadow); memset(&d->vram[slot],0,sizeof(d->vram[slot]));
    s->area[slot]=NULL; s->stats.areas_evicted++;
}
uint32_t desk_accel_place(struct desktop *d, int slot, uint32_t rows, int keep)
{
    struct desk_accel_state *s=state(d);
    if (!s || slot<0 || slot>=DESK_VRAM_ENTRIES) return UINT32_MAX;
    offscreen_sync(d,s);
    if (!s->exa_ready || !rows) return UINT32_MAX;
    exa_owner=s;
    /* Entries the compositor dropped (vram_free) return their areas. */
    for (int j=0;j<DESK_VRAM_ENTRIES;j++)
        if (s->area[j] && j!=slot && d->vram[j].kind==DESK_VRAM_NONE) { exaOffscreenFree(&s->screen,s->area[j]); s->area[j]=NULL; }
    int size=(int)(rows*s->row_bytes);
    ExaOffscreenArea *a=s->area[slot];
    if (a && keep && a->size>=size && a->offset+size<=a->base_offset+a->size) {
        a->last_use=s->screen.priv.offScreenCounter++;   /* ExaOffscreenMarkUsed */
        exa_owner=NULL;
        return (uint32_t)a->offset/s->row_bytes;
    }
    if (a) { exaOffscreenFree(&s->screen,a); s->area[slot]=NULL; }
    a=exaOffscreenAlloc(&s->screen,size,(int)s->row_bytes,slot==0 ? TRUE : FALSE,slot_save,(pointer)(uintptr_t)(slot+1));
    exa_owner=NULL;
    if (!a) { s->stats.place_failures++; return UINT32_MAX; }
    s->area[slot]=a; s->stats.areas_allocated++;
    DESK_TRACE(d,DT_ALLOCATION,1,slot,a->offset,a->size,d->vram_epoch);
    return (uint32_t)a->offset/s->row_bytes;
}
/* ---------------------------------------------------------------------
 * 4. Banded downward moves (see accel_backend.h). The staging rows are one
 * removable EXA area: the locked wallpaper or a later placement may kick it
 * out (its save procedure forgets it) and the next tall downward move asks
 * again; when nothing fits, the move is copied as before (band_nofit). */
static void band_save(ScreenPtr screen, ExaOffscreenArea *area)
{
    struct desk_accel_state *s=screen->owner;
    if (s->band==area) { s->band=NULL; s->stats.areas_evicted++; }
}
static uint32_t band_area(struct desktop *d, struct desk_accel_state *s, uint32_t rows)
{
    offscreen_sync(d,s);
    if (!s->exa_ready || !rows) return UINT32_MAX;
    int size=(int)(rows*s->row_bytes);
    exa_owner=s;
    ExaOffscreenArea *a=s->band;
    if (a && a->size>=size && a->offset+size<=a->base_offset+a->size) {
        a->last_use=s->screen.priv.offScreenCounter++;   /* ExaOffscreenMarkUsed */
    } else {
        if (a) { exaOffscreenFree(&s->screen,a); s->band=NULL; }
        a=exaOffscreenAlloc(&s->screen,size,(int)s->row_bytes,FALSE,band_save,NULL);
        if (a) { s->band=a; s->stats.areas_allocated++; }
    }
    exa_owner=NULL;
    return a ? (uint32_t)a->offset/s->row_bytes : UINT32_MAX;
}
/* One copy of box `b` clipped to destination rows [r0, r1); `from_row` >= 0
 * reads the source from the staging rows starting there (for destination
 * row r0) instead of the scanout. */
/* fx-deskmotion2 (T23 model, 1000x640 drag moving 24-36 rows a frame:
 * bands grown by a fixed rule wrote their first rows after the beam; the
 * round 4-6 model did not check batched copies against the beam). A band
 * writes its first k rows last (their pixels are the source of the rows
 * below), after the stash of the next band's source and its own other rows.
 * From a start `at`, with the engine `spent` ns into the move (the lower
 * rows copied whole first), each band [y, y + size) is the largest whose
 * first row is written before the beam scans it: spent + (k + size) rows of
 * engine time plus the margin within the beam's time to reach row y. Bands
 * of at least k rows (the stash's own size). `band_ns`: each band's CPU
 * time between its steps (synchronous requests: the kernel's entry and sync
 * per step; 0 with markers, which queue the steps back to back). The band
 * count, sizes in `out`; 0 when some band cannot beat the beam (or more
 * than `max`). */
static int band_sizes(const struct beam *bm, uint64_t at, int top, int bottom, uint64_t spent, int k,
                      uint64_t row_ns, uint64_t band_ns, int *out, int max)
{
    int count=0;
    if (!row_ns || k<=0) return 0;
    for (int y=top;y<bottom;count++) {
        if (count>=(out ? max : DESK_ACCEL_BAND_MAX)) return 0;
        uint64_t reach=beam_scan(bm,at,y)-at, need=spent+band_ns+DESK_ACCEL_BEAM_MARGIN_NS+(uint64_t)k*row_ns;
        uint64_t fit=reach>need ? (reach-need)/row_ns : 0;
        if (fit<(uint64_t)k) return 0;
        int size=fit>=(uint64_t)(bottom-y) ? bottom-y : (int)fit;
        if (out) out[count]=size;
        spent+=(uint64_t)((y+size<bottom ? k : 0)+size)*row_ns+band_ns;
        y+=size;
    }
    return count;
}
static int band_step(struct ciuki_rect *steps, int *count, int max, struct desk_box b, int r0, int r1,
                     int dx, int k, int from_row, int to_row)
{
    int a0=b.y>r0 ? b.y : r0, a1=b.y+b.h<r1 ? b.y+b.h : r1;
    if (b.w<=0 || a1<=a0) return 0;
    if (*count==max) return -1;
    int sx=b.x-dx;
    struct ciuki_rect *r=&steps[(*count)++];
    if (to_row>=0) *r=(struct ciuki_rect){sx,a0-k,sx,to_row+(a0-r0),(uint32_t)b.w,(uint32_t)(a1-a0)};   /* stash */
    else if (from_row>=0) *r=(struct ciuki_rect){sx,from_row+(a0-r0),b.x,a0,(uint32_t)b.w,(uint32_t)(a1-a0)};
    else *r=(struct ciuki_rect){sx,a0-k,b.x,a0,(uint32_t)b.w,(uint32_t)(a1-a0)};
    return 0;
}
int desk_accel_band_plan(struct desktop *d, const struct desk_box *boxes, int n, const struct ciuki_rect *copy,
                         struct ciuki_rect *steps, int max, int *first_visible)
{
    int k=copy->dst_y-copy->src_y, dx=copy->dst_x-copy->src_x;
    if (desk_accel_band_disabled || k<=0 || n<=0 || !boxes || !steps ||
        desk_accel_select(d)!=&desk_accel_engine) return 0;
    int top=INT_MAX, bottom=INT_MIN;
    for (int i=0;i<n;i++) {
        if (boxes[i].w<=0 || boxes[i].h<=0) continue;
        if (boxes[i].y<top) top=boxes[i].y;
        if (boxes[i].y+boxes[i].h>bottom) bottom=boxes[i].y+boxes[i].h;
    }
    /* A copy no taller than the first band is done within the blank. */
    if (top>=bottom || bottom-top<=(int)DESK_ACCEL_BAND_ROWS) return 0;
    struct desk_accel_state *s=state(d);
    if (!s) return 0;
    /* fx-deskaccel round 6: only the rows the beam would cross are banded.
     * A plain copy of a downward move is written bottom-up, reaching the top
     * row last: when the beam leaves it time for the whole copy soon (within
     * DESK_ACCEL_SINGLE_WAIT_NS), there are no bands at all (desk_accel_
     * copy_wait schedules it). Otherwise the rows from `split` down are
     * copied whole first, bottom-up, while the beam is still above the
     * region, and only [top, split) is banded; the bands start right after
     * that copy, so the lower rows take the time the beam needs to reach
     * the region's top minus the first band. Without the timing: all bands. */
    int split=bottom;
    struct beam bm;
    /* fx-deskmotion2: with the timing known, the start and the band sizes
     * are chosen together against the beam (band_sizes): `at` the planned
     * start (desk_accel_copy_wait then starts the visible steps there),
     * `row_ns` the engine's time for one row of the region. */
    uint64_t at=UINT64_MAX, row_ns=0, band_ns=0;
    s->band_start=0;
    timing_ensure(d,s);
    if (desk_accel_select(d)==&desk_accel_engine && !s->vblank_off && beam_model(d,s,&bm)) {
        uint64_t px=0;
        for (int i=0;i<n;i++) if (boxes[i].w>0 && boxes[i].h>0) px+=(uint64_t)boxes[i].w*(uint64_t)boxes[i].h;
        uint64_t now=clock_ns(d), single=beam_start(&bm,now,top,bottom,engine_ns(s,px));
        if (single!=UINT64_MAX && single-now<=DESK_ACCEL_SINGLE_WAIT_NS) { s->stats.beam_single++; return 0; }
        row_ns=engine_ns(s,px)/(uint64_t)(bottom-top);
        /* Synchronous steps (no markers): three per box and band, each a
         * request the kernel answers after the engine (round 6: 25 us). */
        band_ns=d->accel_markers>0 && (d->accel_caps&CIUKI_ACCEL_CAP_MARKERS) ? 0 : (uint64_t)n*3u*DESK_ACCEL_STEP_NS;
        /* Candidates: now, and the moment the beam has left the rows (the
         * longest time before it scans the region's top again). The first
         * where every band's first rows beat the beam; the lower rows are
         * copied whole first where the beam leaves time for them. */
        uint64_t cand[2]={now,beam_scan(&bm,now,bottom-1)+bm.period/bm.total};
        for (int c=0;c<2 && at==UINT64_MAX && row_ns;c++) {
            uint64_t t=cand[c];
            if (beam_scan(&bm,t,top)>beam_scan(&bm,t,bottom-1)) continue;   /* the beam is inside the rows */
            int cut=bottom;
            uint64_t band0=row_ns*(DESK_ACCEL_BAND_ROWS+2u*(uint64_t)k);
            uint64_t budget=beam_scan(&bm,t,top)-t;
            budget=budget>band0+DESK_ACCEL_BEAM_MARGIN_NS ? budget-band0-DESK_ACCEL_BEAM_MARGIN_NS : 0;
            uint64_t lower=budget/row_ns;
            if (lower>=(uint64_t)DESK_ACCEL_BAND_ROWS) {
                cut=lower>=(uint64_t)(bottom-top-(int)DESK_ACCEL_BAND_ROWS) ? top+(int)DESK_ACCEL_BAND_ROWS : bottom-(int)lower;
                if (cut-top<k) cut=top+k<bottom ? top+k : bottom;
            }
            for (int whole=cut<bottom;whole>=0 && at==UINT64_MAX;whole--) {
                int sp=whole ? cut : bottom;
                if (band_sizes(&bm,t,top,sp,(uint64_t)(bottom-sp)*row_ns,k,row_ns,band_ns,NULL,0)>0) { at=t; split=sp; }
            }
        }
        if (at!=UINT64_MAX) s->band_start=at;
        else s->stats.band_late++;   /* no start keeps every band ahead: the growth rule, as before */
    }
    uint32_t stage=band_area(d,s,2u*(uint32_t)k);
    if (stage==UINT32_MAX) { s->stats.band_nofit++; return 0; }
    int count=0, visible=-1, whole=split<bottom;
    int band_bottom=bottom; bottom=split;
    int sizes[DESK_ACCEL_BAND_MAX], planned=at!=UINT64_MAX ?
        band_sizes(&bm,at,top,bottom,whole ? (uint64_t)(band_bottom-split)*row_ns : 0,k,row_ns,band_ns,sizes,DESK_ACCEL_BAND_MAX) : 0;
    for (int y=top, i=0; y<bottom; i++) {
        int size=i<planned ? sizes[i] : (int)DESK_ACCEL_BAND_ROWS+(y-top)/2;
        if (size<k) size=k;
        int y1=y+size<bottom ? y+size : bottom, head=y+k<y1 ? y+k : y1;
        int save=(int)stage+(i%2)*k, load=(int)stage+((i+1)%2)*k;
        /* 1. Stash the source of the next band's first k rows: writing this
         *    band destroys it (scanout rows [y1-k, y1)). */
        if (y1<bottom)
            for (int b=0;b<n;b++) if (band_step(steps,&count,max,boxes[b],y1,y1+k,dx,k,-1,save)) return 0;
        if (visible<0) {
            visible=count;
            /* Round 6: the lower rows [split, bottom), one plain copy in
             * copy_each's order (pixman bands bottom-up, x against the move):
             * their sources lie above `split` only up to split - k, rows no
             * band has written yet. */
            if (whole) for (int last=n-1;last>=0;) {
                int first=last;
                while (first>0 && boxes[first-1].y==boxes[last].y) first--;
                for (int j=first;j<=last;j++) {
                    int b=dx>0 ? last-(j-first) : j;
                    if (band_step(steps,&count,max,boxes[b],split,band_bottom,dx,k,-1,-1)) return 0;
                }
                last=first-1;
            }
        }
        /* 2. The band below its first k rows, straight from the scanout: its
         *    source rows are intact. Same order as copy_each (pixman bands
         *    bottom-up, x against the move), so no box overwrites another's
         *    unread source; within a box the engine picks the direction. */
        for (int last=n-1;last>=0;) {
            int first=last;
            while (first>0 && boxes[first-1].y==boxes[last].y) first--;
            for (int j=first;j<=last;j++) {
                int b=dx>0 ? last-(j-first) : j;
                if (band_step(steps,&count,max,boxes[b],head,y1,dx,k,-1,-1)) return 0;
            }
            last=first-1;
        }
        /* 3. The band's first k rows: band 0 from the scanout (rows above the
         *    region, untouched), later bands from the stash. */
        for (int b=0;b<n;b++) if (band_step(steps,&count,max,boxes[b],y,head,dx,k,i ? load : -1,-1)) return 0;
        y=y1;
    }
    if (visible<0 || !count) return 0;
    *first_visible=visible;
    s->stats.band_moves++; s->stats.band_steps+=(uint64_t)count; s->stats.band_split+=(uint64_t)whole;
    return count;
}
void desk_accel_release(struct desktop *d)
{
    struct desk_accel_state *s=d->accel_state;
    if (!s) return;
    exa_fini(s);
    free(s); d->accel_state=NULL;
}
