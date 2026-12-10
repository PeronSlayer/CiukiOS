/* fx-anim3d: large window animations through the 3D engine (anim3d.h,
 * docs/design/window-animations.md section 16). Integer code: the floating
 * point of the 3D path is Mesa's (sdk/mesa/compositor.c).
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "anim3d.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

const struct desk_gpu_backend *desk_gpu_backend_override;
/* compositor.c (round 3); weak like every hook between the two files. */
extern void desk_accel_rows_back(struct desktop *) __attribute__((weak));
extern uint64_t desk_prestage_px(const struct desktop *, int, struct desk_box) __attribute__((weak));
extern uint32_t desk_accel_keep_rows(const struct desktop *, int) __attribute__((weak));   /* round 5 */

enum { G_IDLE, G_PENDING, G_LOADING, G_RUNNING };
/* One motion at a time (the desktop animates one window), one desktop a
 * process; `d` names the desktop the state belongs to. */
static struct {
    struct desktop *d;
    const struct desk_gpu_backend *b;
    int state, open, lost, moved;
    unsigned reason, strips, loaded;
    uint64_t began_ns, last_tick_ns, open_ns;
    struct desk_box drawn;      /* the image's box the screen shows from the 3D engine */
    uint64_t start_ns;          /* round 2: the predicted start of the 3D motion (predicted_start) */
    /* round 2 (lead decision 7): an open, restore or maximise of a maximised
     * window (opening); final: 1 its last frame (the whole image at its
     * frame, exact) is placed, 2 drawn. */
    int opening, final; /* final: 1 exact requested, 2 complete, 3 exact queued */
    /* round 3: the strips still to load (bit k: strip k); the image box whose
     * front-plane pages are still to use before the motion moves (rows used
     * so far: the kernel zeroes a page at its first use); work queued since
     * the last finish (a 3D frame's copy, a load's or a probe's draw);
     * resident: the motion took the resident strips over. */
    uint64_t need;
    struct desk_box touch; int touched;
    int queued, resident;
    uint32_t generation;        /* round 3: the framebuffer generation the device was opened for */
    int index;                  /* round 4: the motion's window (prepare's index) */
    /* round 5: the loaded strips' content hashes (strip_hash), bit k of
     * hashed: hash[k] is strip k's */
    uint64_t hashed, hash[64];
} g;
static int disabled;            /* a 3D fault: the CPU paths for the rest of the session */
static uint64_t learned_ps;     /* this machine's 3D frame time a drawn pixel, smoothed */
/* round 3: the last 3D frame's copy stayed queued (the kernel's retained
 * ring: present_overlap); the finish waits seen last (smoothed, ns).
 * Round 4 (lead decision 2026-11-22 17:40 item 3): the kernel queues the
 * desktop's copies whatever display3d.cfg present_overlap says
 * (savage3d_owner.c mesa_open), so a session starts expecting it; a reply
 * that says the copy completed (a kernel without the retained ring) turns
 * it off until a queued one is seen again. */
static int async_seen=1;
/* Round 4 (anim3d.h): host tests' switches for the comparison with rounds 2
 * and 3 (no resident strips nor scene staged ahead; no eviction). */
int desk_anim3d_resident_disabled, desk_anim3d_evict_disabled, desk_anim3d_prepare_round3;
/* Round 4 item 1: the resident strips evicted for the 2D path's off-screen
 * memory (desk_anim3d_evict): their device closed at `at_ns`; they are built
 * again in the first idle turn without 2D pressure (resident_step). */
static struct { uint64_t count, close_ns, at_ns; int pending; } evicted;
static uint64_t wait_ns;
static uint32_t heap_bytes;     /* the card texture heap the last QUERY of the whole heap offered */
/* Round 5 (lead decision 2026-11-22 21:25 item 1, anim3d.h): the off-screen
 * rows the open device leaves to the 2D path (keep_rows of its OPEN), and
 * the last layout found too small for a window's resident strips (asked
 * again only when the rows the 2D path needs, the window's size or the
 * mode change). */
int desk_anim3d_keep_disabled;
int desk_anim3d_cpu_yield_disabled;   /* fx-uiperf round 3 (anim3d.h) */
static uint32_t dev_keep;
static struct { uint32_t keep, w, h, generation, texture; int valid; } nofit;
static uint64_t nofit_count;
/* The calibration (anim3d.h DESK_GPU_PROBE_FIXED_NS): its device is g's
 * (g.open, g.b, g.d) while g.state stays G_IDLE. */
static struct {
    int step, failures;         /* step 1: open, 2: the strip loaded, 3: its box used */
    uint64_t retry_ns, open_ns, fill_ps;
    /* round 2: the strip's upload (Mesa's texstore and tiling, the kernel's
     * write-combined transfer), ps a texture byte; the open's time is open_ns */
    uint64_t load_ns, upload_ps_b;
    struct desk_box box;        /* the probe's: the window's frame on the screen */
    int touched;                /* round 3: rows of the box whose plane pages were used */
    /* fx-animsmooth (anim3d.h DESK_GPU_CAL_SAMPLES): samples taken, when the
     * next may start, and the best of each rate; open_ns, upload_ps_b and
     * fill_ps hold the best once a sample is in */
    unsigned samples;
    uint64_t again_ns, best_open_ns, best_upload_ps_b, best_fill_ps;
    uint64_t sample_open_ns, sample_upload_ps_b;   /* the running sample's */
} cal;
/* round 3 (anim3d.h): the resident strips of the focused maximised window,
 * in g's device while g.state stays G_IDLE and no calibration runs. */
static struct {
    int client;                 /* -1: none */
    struct desk_box frame;      /* the image box (the frame's on-screen part) they carry */
    const uint32_t *pixels;     /* the RAM frame they were imaged from */
    unsigned strips;
    uint64_t stale;             /* strips whose RAM rows changed since their upload (or never uploaded) */
    uint64_t changed_ns;        /* the last change of the RAM frame over the frame */
    int touched;                /* rows of the frame whose front-plane pages were used */
    /* round 4 item 5: the candidate last seen (slot and window id): a new
     * one (a maximised window that appeared or gained focus) is prepared at
     * once, without the quiet time a painting window waits for */
    int seen_client; uint32_t seen_id;
    uint32_t window_id;         /* round 5: the window id of `client` when imaged */
    int parked;                 /* round 5: kept without loads while not the candidate (sticky) */
    int fresh;                  /* round 5: the candidate again: loads without the quiet time until all are in */
    uint64_t hashed, hash[64];  /* round 5: as g's, for the resident strips */
} res={.client=-1,.seen_client=-1};
/* Round 5: a strip marked stale (the RAM frame was composed over it: a
 * raise, a menu, the window's own paint) is uploaded again only when its
 * texels changed. Its texels as the backend uploads them (sdk/mesa/
 * compositor.c cm_comp_load: image rows first - 1 .. first + rows, clamped,
 * of its columns; GL_RGB, so without the top byte) are hashed, two 32-bit
 * multiplicative lanes (64 bits: a false match about once in 2^64), the
 * hash kept with the upload. The T23 model prices it at 2 ns a byte
 * (desk_anim3d_hash_hook, host tests only); an upload costs about 14.6 ns a
 * byte there (the calibration's upload_ps_b). */
void (*desk_anim3d_hash_hook)(uint64_t bytes);
static uint32_t strip_w(uint32_t w);
static uint64_t strip_hash(const uint32_t *px, uint32_t stride, uint32_t w, uint32_t h, unsigned k)
{
    uint32_t t=strip_w(w), cols=(w+t-1u)/t, first=(k/cols)*DESK_GPU_STRIP_INNER, x0=(k%cols)*t;
    uint32_t rows=h-first<DESK_GPU_STRIP_INNER ? h-first : DESK_GPU_STRIP_INNER, cw=w-x0<t ? w-x0 : t;
    uint32_t a=2166136261u, b=0x9e3779b9u;
    for (int32_t y=(int32_t)first-1;y<=(int32_t)(first+rows);y++) {
        uint32_t yy=y<0 ? 0u : (uint32_t)y>=h ? h-1u : (uint32_t)y;
        const uint32_t *row=px+(size_t)yy*stride+x0;
        for (uint32_t x=0;x<cw;x++) { uint32_t v=row[x]&0xffffffu; a=(a^v)*16777619u; b=(b^v)*0x85ebca6bu; b^=b>>13; }
    }
    if (desk_anim3d_hash_hook) desk_anim3d_hash_hook((uint64_t)(rows+2u)*cw*4u);
    return (uint64_t)a<<32|b;
}

static const char *const reason_names[]={"off","on","unavailable","refused","memory","slow","busy","lease","yield",
    "fault","disabled","late","cursor","uncalibrated","start","load"};
const char *desk_anim3d_reason_name(unsigned r)
{ return r<sizeof(reason_names)/sizeof(reason_names[0]) ? reason_names[r] : "off"; }
static const struct desk_gpu_backend *backend(void)
{
    if (desk_gpu_backend_override) return desk_gpu_backend_override;
    return &desk_gpu_mesa ? &desk_gpu_mesa : NULL;
}
static uint64_t clock_ns(const struct desktop *d) { return d->time_ns ? d->time_ns() : d->now_ns; }
/* Private workload records use the same wrappers for playback, idle
 * warming and calibration. Endpoints are taken before any serialization. */
static int trace_gpu_open(struct desktop *d, const struct desk_gpu_backend *b,
                          uint32_t keep, uint32_t need, unsigned origin, uint64_t *spent)
{
    int timed=d->workload_trace || spent;
    uint64_t begin=timed ? clock_ns(d) : 0;
    int e=b->open(b->ctx,d->width,d->height,d->accel_generation,keep);
    int saved=errno;
    uint64_t end=timed ? clock_ns(d) : 0;
    if (spent) *spent=end>=begin ? end-begin : 0;
    DESK_TRACE(d,DT_GPU,0,begin,end,keep,need,e,origin);
    errno=saved; return e;
}
static int trace_gpu_image(struct desktop *d, const struct desk_gpu_backend *b,
                           const uint32_t *p, uint32_t stride, uint32_t w, uint32_t h, unsigned origin)
{
    uint64_t begin=d->workload_trace ? clock_ns(d) : 0;
    int n=b->image(b->ctx,p,stride,w,h);
    int saved=errno;
    uint64_t end=d->workload_trace ? clock_ns(d) : 0;
    DESK_TRACE(d,DT_GPU,5,begin,end,n,stride,w,h,origin);
    errno=saved; return n;
}
static int trace_gpu_load(struct desktop *d, const struct desk_gpu_backend *b,
                          unsigned k, unsigned origin, uint64_t *spent)
{
    int timed=d->workload_trace || spent;
    uint64_t begin=timed ? clock_ns(d) : 0;
    int e=b->load(b->ctx,k);
    int saved=errno;
    uint64_t end=timed ? clock_ns(d) : 0;
    if (spent) *spent=end>=begin ? end-begin : 0;
    DESK_TRACE(d,DT_GPU,1,begin,end,k,e,origin);
    errno=saved; return e;
}
void desk_anim3d_trace(struct desktop *d)
{
    if (!d->workload_trace) return;
    int own=g.d==d;
    DESK_TRACE(d,DT_GPU_STATE,own,own ? g.state : G_IDLE,own && g.open,
        own ? g.generation : 0,own ? dev_keep : 0,own && g.queued,own ? g.index : -1,
        own && g.resident,own ? g.strips : 0,own ? g.loaded : 0,own ? g.need : 0,own ? g.hashed : 0,
        own ? g.drawn.x : 0,own ? g.drawn.y : 0,own ? g.drawn.w : 0,own ? g.drawn.h : 0,
        own ? res.window_id : 0,own ? res.client : -1,
        own ? res.frame.x : 0,own ? res.frame.y : 0,own ? res.frame.w : 0,own ? res.frame.h : 0,
        own ? res.strips : 0,own ? res.stale : 0,own ? res.hashed : 0,own ? res.touched : 0,
        own && res.parked,own && res.fresh,own && res.pixels==d->pixels,
        cal.step,cal.samples,learned_ps,wait_ns,cal.upload_ps_b,cal.fill_ps,heap_bytes,
        nofit.valid,nofit.keep,nofit.w,nofit.h,nofit.generation,nofit.texture,disabled,g.lost,g.reason);
    if (own) for (unsigned k=0;k<64;k++) {
        if (g.hashed>>k&1u) DESK_TRACE(d,DT_GPU_HASH,0,k,g.hash[k]);
        if (res.hashed>>k&1u) DESK_TRACE(d,DT_GPU_HASH,1,k,res.hash[k]);
    }
}
static uint64_t rate_ps(void) { return learned_ps>DESK_GPU_PIXEL_PS/4u ? learned_ps : DESK_GPU_PIXEL_PS; }
static int popcount64(uint64_t v) { int n=0; while (v) { v&=v-1u; n++; } return n; }
static uint64_t mask_of(unsigned n) { return n>=64u ? UINT64_MAX : (1ull<<n)-1u; }
/* The strip grid sdk/mesa/compositor.c gives an image (compositor.h
 * CM_COMP_TILE_W, CM_COMP_STRIP_INNER): strips at most 512 texels wide (a
 * power of two from 8), 62 image rows each, row-major. */
static uint32_t strip_w(uint32_t w) { uint32_t t=8; while (t<w) t<<=1; return t>DESK_GPU_STRIP_W ? DESK_GPU_STRIP_W : t; }
static unsigned strip_count(uint32_t w, uint32_t h)
{
    if (!w || !h) return 0;
    uint32_t t=strip_w(w);
    uint64_t n=(uint64_t)((w+t-1u)/t)*(uint64_t)((h+DESK_GPU_STRIP_INNER-1u)/DESK_GPU_STRIP_INNER);
    return n>64u ? 0 : (unsigned)n;
}
static void set_reason(struct desktop *d, unsigned r)
{
    g.reason=r;
    if (d) d->animation.stats.gpu_reason=r;
}
static void close_device(void)
{
    struct desktop *trace_d=g.d;
    uint64_t trace_begin=trace_d && trace_d->workload_trace ? clock_ns(trace_d) : 0;
    if (g.open && g.b && g.b->close) g.b->close(g.b->ctx);   /* CLOSE completes what was queued */
    if (trace_d) DESK_TRACE(trace_d,DT_GPU,4,trace_begin,clock_ns(trace_d),g.open,dev_keep);
    g.open=0; g.queued=0; dev_keep=0; res.parked=0; res.fresh=0; res.hashed=0; g.hashed=0;
    res.client=-1; res.strips=0; res.stale=0; res.touched=0; res.pixels=NULL;
}
/* fx-uiperf round 3 (lead decision, review finding 5): the time from the
 * click to the first frame that moved the image ([desktop] animate
 * start_us) of the last motion of a window above the CPU image budget, as
 * the CPU paths [0] and as a cold 3D motion [1] (its strips not resident)
 * made it on this machine (one with strips to load or a device to open), for closing kinds without [0] and with [1] a
 * scene staged ahead behind the window (prestaged_px: what dominates their
 * first move) and for opening kinds [2] (open, restore, maximise); 0: not
 * measured this session. A cold 3D motion whose measured start in that
 * state is later than the CPU paths' first move keeps the CPU path
 * (gpu=start), as Windows 98's AnimateWindow moves its image from the call:
 * the motion does not wait for the 3D engine where the CPU paths would
 * already move it. Measured, not predicted: predicted_start leaves out the
 * strips' content hashes of a cold close (deskaccel close-unfocused-press:
 * 100 ms predicted, 155 ms measured, the CPU path's first move 124 ms). */
static uint64_t first_ns[2][3];
static unsigned first_slot(int opening, int prestaged) { return opening ? 2u : prestaged ? 1u : 0u; }
void desk_anim3d_first_note(int gpu, int opening, int prestaged, uint64_t ns) { first_ns[gpu ? 1 : 0][first_slot(opening,prestaged)]=ns; }
void desk_anim3d_motion_done(struct desktop *d)
{
    const __typeof__(d->animation.stats) *a=&d->animation.stats;
    const struct desk_sprite *s=&d->animation.sprite;
    int k=d->animation.kind;
    int opening=k==DESK_ANIM_OPEN || k==DESK_ANIM_RESTORE || k==DESK_ANIM_MAXIMISE;
    if (!a->click_ns || a->moved_ns<=a->click_ns || !s->img || s->img_w<=0 || s->img_h<=0) return;
    if (!opening && k!=DESK_ANIM_CLOSE && k!=DESK_ANIM_MINIMISE) return;
    if ((uint64_t)s->img_w*(uint64_t)s->img_h<=desk_sprite_budget_px(d)) return;   /* no 3D candidate */
    if (a->gpu_frames && !a->tex_upload_ns) return;   /* nothing loaded (resident strips): it starts with its first frame */
    desk_anim3d_first_note(a->gpu_frames!=0,opening,a->prestaged_px!=0,a->moved_ns-a->click_ns);
}
void desk_anim3d_reset(void)
{
    struct desktop *was=g.open ? g.d : NULL;
    close_device();
    if (was && desk_accel_rows_back) desk_accel_rows_back(was);   /* the rows back, learnt at once */
    memset(&g,0,sizeof(g));
    memset(&cal,0,sizeof(cal));
    disabled=0; learned_ps=0; async_seen=1; wait_ns=0; heap_bytes=0;
    memset(&evicted,0,sizeof(evicted)); res.seen_client=-1; res.seen_id=0;
    dev_keep=0; memset(&nofit,0,sizeof(nofit)); nofit_count=0;
    memset(first_ns,0,sizeof(first_ns));   /* fx-uiperf round 3 */
}
/* Round 5: the rows the 2D path needs beside window c's strips (compositor.c
 * desk_accel_keep_rows), 0 with round 4's reservation. */
static uint32_t need_rows(const struct desktop *d, int c)
{
    if (desk_anim3d_keep_disabled || !desk_accel_keep_rows) return 0;
    return desk_accel_keep_rows(d,c);
}
/* The card heap a layout must offer for strips of `need` bytes: them, and
 * at least what keeps the strips' texture size (anim3d.h DESK_GPU_HEAP_MIN). */
static uint32_t heap_need(uint32_t need) { return need>DESK_GPU_HEAP_MIN ? need : DESK_GPU_HEAP_MIN; }
/* The rows a device for strips of `need` bytes can leave to the 2D path:
 * `keep` when the layout after them still holds the strips (one QUERY), 0
 * otherwise (the device takes the whole heap, as round 4). */
static uint32_t keep_fit(const struct desktop *d, const struct desk_gpu_backend *b, uint32_t keep, uint32_t need, uint32_t *texture)
{
    uint32_t part=0;
    if (texture) *texture=0;
    if (!keep) return 0;
    int e=b->query(b->ctx,d->width,d->height,d->accel_generation,keep,&part);
    if (texture) *texture=e ? 0 : part;
    return !e && part>=heap_need(need) ? keep : 0;
}
uint32_t desk_anim3d_keeps_rows(const struct desktop *d) { return g.d==d && g.open ? dev_keep : 0; }
static int candidate(const struct desktop *d, struct desk_box *frame);
/* Round 4 (lead decision 2026-11-22 17:40 item 5): an opening motion (open,
 * restore, maximise of a maximised window) ends with its strips holding the
 * window drawn alone at its frame and its front plane drawn there (the exact
 * last frame): when that window is the candidate the device stays and the
 * strips become its resident strips, so a close right after the window
 * appeared moves with its first frame. They now read the RAM frame for later
 * loads; the hold's commit marks stale only what differs from the image
 * (compositor.c hold_commit: outside what the 3D engine's last frame showed,
 * and the window's paints during the motion). 1: kept. */
static int keep_opened(struct desktop *d)
{
    const struct desk_gpu_backend *b=g.b;
    if (desk_anim3d_resident_disabled || desk_anim3d_prepare_round3 || !g.opening || g.final!=2 || g.lost || !g.open || g.state!=G_RUNNING || !b || !b->retain ||
        !b->finish || !d->pixels || !d->animation.active) return 0;
    struct desk_box frame;
    int c=candidate(d,&frame);
    if (c<0 || c!=g.index || frame.x!=g.drawn.x || frame.y!=g.drawn.y || frame.w!=g.drawn.w || frame.h!=g.drawn.h) return 0;
    /* Round 5: only a device that leaves the 2D path the rows it needs now. */
    if (need_rows(d,c)>dev_keep) return 0;
    int n=b->retain(b->ctx,d->pixels+(size_t)frame.y*d->width+(size_t)frame.x,d->width,(uint32_t)frame.w,(uint32_t)frame.h);
    if (n<=0 || (unsigned)n!=g.strips) return 0;
    res.client=c; res.frame=frame; res.pixels=d->pixels; res.strips=(unsigned)n; res.stale=0; res.touched=frame.h; res.changed_ns=0;
    res.seen_client=c; res.seen_id=d->clients[c].window_id; res.window_id=d->clients[c].window_id;
    res.hashed=g.hashed; memcpy(res.hash,g.hash,sizeof(res.hash));
    return 1;
}
void desk_anim3d_end(struct desktop *d)
{
    if (g.d!=d) return;
    /* Round 3: no motion and no calibration: the resident strips' device
     * stays for the next motion's decision (desk_anim3d_prepare closes it
     * when that motion is not the 3D engine's). */
    if (g.state==G_IDLE && !cal.step && g.open && !g.lost) return;
    if (keep_opened(d)) {
        /* (what the last frame queued is finished by the next frame's fence) */
        g.state=G_IDLE; g.lost=0; g.moved=0; g.loaded=g.strips; g.drawn=(struct desk_box){0,0,0,0};
        g.opening=0; g.final=0; g.need=0; g.touch=(struct desk_box){0,0,0,0}; g.touched=0; g.resident=0;
        g.reason=DESK_GPU_OFF;
        return;
    }
    close_device();
    /* A motion takes over a calibration's device: it starts again later. */
    if (cal.step) { cal.step=0; cal.retry_ns=0; }
    g.state=G_IDLE; g.lost=0; g.moved=0; g.strips=g.loaded=0; g.drawn=(struct desk_box){0,0,0,0};
    g.opening=0; g.final=0; g.need=0; g.touch=(struct desk_box){0,0,0,0}; g.touched=0; g.resident=0;
    g.reason=DESK_GPU_OFF;   /* the motion's record keeps its own (set_reason) */
}
/* An error of the device: a game or another client took it, or the
 * display is not the desktop's (EACCES/EBUSY: this motion only), or a
 * fault (anything else: the 3D path is off for the session, as the
 * kernel's own quarantine leaves 3D off). */
static void lose(struct desktop *d, int e)
{
    unsigned r=e==-EBUSY ? DESK_GPU_BUSY : e==-EACCES ? (g.state==G_RUNNING ? DESK_GPU_YIELD : DESK_GPU_LEASE) : DESK_GPU_FAULT;
    /* An OPEN the kernel refuses (heap or engine not available now, mode
     * changing) is a refusal, not a fault of a running client. */
    if (r==DESK_GPU_FAULT && !g.open) r=DESK_GPU_REFUSED;
    if (r==DESK_GPU_FAULT) disabled=1;
    set_reason(d,r);
    close_device();
    g.lost=1;
    /* An opening motion lost before its last frame: the commit presents the
     * whole box (the screen does not show the window there yet). */
    if (g.opening && g.final!=2 && d) desk_hold_gpu_uncover(d);
}
/* Round 3: an error of the resident strips' device outside a motion: a game
 * took it (EACCES, EBUSY: asked again later), or a fault (no 3D path for
 * the session). 2: the device closed (the rows are back). */
static int resident_fail(int e)
{
    close_device();
    /* EACCES: the display is not the desktop's or another client took the
     * device (drm.c drm_yield_desktop); EBUSY: busy; ENODEV: the mode changed
     * under it. Anything else is a fault. */
    int yield=e==-EACCES || e==-EBUSY || e==-ENODEV;
    if (!yield) disabled=1;
    char line[96];
    int n=snprintf(line,sizeof(line),"[desktop] anim3d resident error=%d result=%s\n",e,yield ? "yield" : "fault");
    if (n>0) (void)!write(STDERR_FILENO,line,(size_t)n<sizeof(line) ? (size_t)n : sizeof(line)-1u);
    return 2;
}
/* fx-anim3d round 2: a 3D motion's start from the click on this machine:
 * the device's opening (the calibration's), the strips' upload at the
 * calibrated rate, and the scene behind (the hold's box) staged before the
 * image moves. Round 3: the front-plane pages of the image used first (the
 * kernel zeroes each at its first use, DESK_GPU_ZERO_PS_B a byte), no
 * opening when the device is open, and no staging before the first frame
 * when the frames are asynchronous (the hold stages beside them). */
static uint64_t predicted_start(uint32_t need, struct desk_box hold, int fading, int open_needed, uint64_t image_px, int resident_hit,
                                uint64_t prestaged)
{
    if (resident_hit && !need && !image_px) return DESK_FRAME_NS;
    uint64_t px=hold.w>0 && hold.h>0 && !async_seen ? (uint64_t)hold.w*(uint64_t)hold.h : 0;
    px=px>prestaged ? px-prestaged : 0;   /* the scene behind staged ahead (compositor.c prestage) */
    uint64_t work=(uint64_t)need*cal.upload_ps_b/1000ull+px*desk_sprite_stage_ps()/1000ull+image_px*4u*DESK_GPU_ZERO_PS_B/1000ull;
    /* Whole waiting frames: each does about three quarters of its work budget
     * of strips and staging (the T23 model: 12 of 13.6 ms); a motion whose
     * first half the CPU draws (an open's fade-in) about half of it. Then
     * the first moving frame. */
    uint64_t per=fading ? DESK_GPU_FRAME_WORK_NS/2u : DESK_GPU_FRAME_WORK_NS*3u/4u;
    return (open_needed ? cal.open_ns : 0)+(work+per-1u)/per*DESK_FRAME_NS+DESK_FRAME_NS;
}
static int backend_ok(const struct desk_gpu_backend *b, int opening)
{
    return b && b->query && b->open && b->image && b->load && b->probe && b->draw && b->present && b->close && b->texture_need &&
        (!opening || b->draw_exact);
}
/* The window the resident strips and the pre-staged scene serve (anim3d.h
 * desk_anim3d_candidate): the focused maximised window, visible, above the
 * CPU image budget, on a machine whose 3D rate is measured and whose image
 * at full size fits a refresh at that rate. */
static int candidate(const struct desktop *d, struct desk_box *frame)
{
    if (desk_anim3d_resident_disabled || disabled || !cal.fill_ps || !d->time_ns || !d->accel || !d->hw_cursor || !d->pixels || d->saver_active ||
        d->flip_front || d->flip_page || d->v3_lease_state) return -1;
    int i=d->focus;
    /* Round 4: the Start menu takes the focus while it is open and gives it
     * back (shell.c desk_menu_open/close: menu_focus); the window keeps its
     * strips meanwhile instead of closing and opening the device around
     * every menu (each 53 ms of idle work on the T23 model). */
    if (i<0 && d->menu_open) i=d->menu_focus;
    if (i<0 || i>=DESK_CLIENTS) return -1;
    const struct desk_client *c=&d->clients[i];
    if (!c->window || !c->zoomed || c->collapsed || !desk_scene_visible(d,c)) return -1;
    struct desk_box outer=desk_outer(c), on;
    if ((uint64_t)outer.w*(uint64_t)outer.h<=desk_sprite_budget_px(d)) return -1;
    if (!desk_intersect(c->frame,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&on)) return -1;
    if ((uint64_t)on.w*(uint64_t)on.h*rate_ps()/1000ull+DESK_GPU_FRAME_NS>DESK_SPRITE_FRAME_NS) return -1;
    if (!strip_count((uint32_t)on.w,(uint32_t)on.h)) return -1;
    /* (its strips fit the card texture heap the last QUERY offered) */
    const struct desk_gpu_backend *b=backend();
    if (b && b->texture_need && heap_bytes && b->texture_need((uint32_t)on.w,(uint32_t)on.h)>heap_bytes) return -1;
    if (frame) *frame=on;
    return i;
}
int desk_anim3d_candidate(const struct desktop *d) { return candidate(d,NULL); }
/* The motion's decision (desk_anim3d_prepare): 1 when the 3D engine will
 * carry it (its device is open), 0 otherwise. */
static int prepare(struct desktop *d, struct desk_box hold, struct desk_box image, int kind, int index)
{
    /* Round 2 (lead decision 7): opening kinds of a maximised window too (the
     * window is maximised after the change: its frame is the image). */
    int opening=kind==DESK_ANIM_OPEN || kind==DESK_ANIM_RESTORE || kind==DESK_ANIM_MAXIMISE;
    int maximised=index>=0 && index<DESK_CLIENTS && d->clients[index].zoomed;
    if (!opening && kind!=DESK_ANIM_CLOSE && kind!=DESK_ANIM_MINIMISE) return 0;
    if (opening && !maximised) return 0;
    if (!d->time_ns || hold.w<=0 || hold.h<=0) return 0;
    /* A close's whole box changes in its first moving frame; an opening
     * motion's largest frame is its image at full size. */
    uint64_t px=opening ? (uint64_t)image.w*(uint64_t)image.h : (uint64_t)hold.w*(uint64_t)hold.h;
    if (px<=desk_sprite_budget_px(d)) return 0;   /* the CPU path draws its whole motion */
    if (disabled) { g.reason=DESK_GPU_DISABLED; return 0; }
    const struct desk_gpu_backend *b=backend();
    if (!backend_ok(b,opening)) { g.reason=DESK_GPU_UNAVAILABLE; return 0; }
    /* The 3D engine's copy would cover a software pointer (its save-under is RAM). */
    if (!d->hw_cursor) { g.reason=DESK_GPU_CURSOR; return 0; }
    if (d->saver_active || d->flip_front || d->flip_page || !d->accel) return 0;
    if (!cal.fill_ps) { g.reason=DESK_GPU_UNCALIBRATED; return 0; }
    uint32_t texture=0;
    int e=b->query(b->ctx,d->width,d->height,d->accel_generation,0,&texture);
    if (e) { g.reason=e==-EBUSY ? DESK_GPU_BUSY : e==-EACCES ? DESK_GPU_REFUSED : DESK_GPU_UNAVAILABLE; return 0; }
    heap_bytes=texture;
    /* The strips carry the image (the frame's on-screen part), not the shadow. */
    struct desk_box on;
    if (!desk_intersect(image,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&on)) return 0;
    uint32_t need=b->texture_need((uint32_t)on.w,(uint32_t)on.h);
    if (!need || need>texture) { g.reason=DESK_GPU_MEMORY; return 0; }
    /* Its first moving frame shows nearly the whole image from the 3D engine
     * (the quads and their copy to the screen) beside the rows it uncovers:
     * the image at full size must fit the image's part of a refresh
     * (DESK_SPRITE_FRAME_NS, the rest is the rows') at this machine's
     * measured rate, or the CPU paths' slower-but-fitting motion is kept. */
    uint64_t image_px=(uint64_t)on.w*(uint64_t)on.h;
    if (image_px*rate_ps()/1000ull+DESK_GPU_FRAME_NS>DESK_SPRITE_FRAME_NS) { g.reason=DESK_GPU_SLOW; return 0; }
    /* Round 3: the resident strips carry this close's or minimise's image
     * already (the same window at the same frame), with its front-plane
     * pages used: the motion starts with its first frame. */
    int open_now=g.d==d && g.open && g.b==b && g.generation==d->accel_generation;
    /* The resident device may have been taken while the desktop was not
     * looking (another client's OPEN closes the desktop's client in the
     * kernel, drm.c drm_yield_desktop): one finish proves it is still the
     * desktop's, or it is opened anew. */
    if (g.d==d && g.open && (!open_now || (b->finish && b->finish(b->ctx)))) {
        close_device(); open_now=0;
        if (desk_accel_rows_back) desk_accel_rows_back(d);
    }
    int resident_hit=open_now && !opening && res.client==index && res.strips &&
        res.frame.x==on.x && res.frame.y==on.y && res.frame.w==on.w && res.frame.h==on.h && b->retain;
    uint32_t load_bytes=resident_hit ? (uint32_t)popcount64(res.stale)*(need/(res.strips ? res.strips : 1u)) : need;
    uint64_t touch_px=resident_hit ? (uint64_t)on.w*(uint64_t)(res.touched<on.h ? on.h-res.touched : 0) : image_px;
    /* Lead decision 2 (round 2): a window round 4 moves with an image of its
     * own (not maximised) keeps round 4 when the 3D motion would start more
     * than DESK_GPU_START_NS after the click on this machine. */
    int fading=kind==DESK_ANIM_OPEN || kind==DESK_ANIM_RESTORE;
    struct desk_box hold_on;
    uint64_t prestaged=!opening && desk_prestage_px && desk_intersect(hold,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&hold_on) ?
        desk_prestage_px(d,index,hold_on) : 0;
    /* A cold 32-bit close also presents newly uncovered CPU rows before
     * submitting its GPU image. The GPU-only 15/16 allowance left no room
     * for that work (fx-animhw2: an 18.811 ms publication gap). Reserve
     * one quarter refresh cold. Fully staged closes keep the existing GPU
     * allowance: staging is already complete and only the thin newly
     * uncovered perimeter is presented beside the first GPU image. */
    if (!opening && (d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4u)>=4u) {
        /* A retained image can wait for the background slices without a
         * cold OPEN or heap transfer. hold_frame drains those slices before
         * releasing preparation, even when focus invalidated prestaging. */
        uint64_t warm=resident_hit ? image_px : prestaged<image_px ? prestaged : image_px;
        /* Even a hot scene must copy newly uncovered rows to scanout. */
        uint64_t hot=DESK_SPRITE_FRAME_NS;
        uint64_t credit=(hot-DESK_SPRITE_CPU_FRAME_NS)*warm/image_px;
        /* Idle calibration does not measure the native animation turn.
         * Until a playback frame supplies it, retain the cold reserve. */
        uint64_t service=d->frame_service_valid ? d->frame_service_ns : DESK_FRAME_NS/4u;
        /* The base CPU allowance already reserves the service quarter;
         * only the additional warm credit needs this measured deduction. */
        uint64_t allowance=DESK_SPRITE_CPU_FRAME_NS+(credit>service ? credit-service : 0);
        if (image_px*rate_ps()/1000ull+DESK_GPU_FRAME_NS>allowance) {
            g.reason=DESK_GPU_SLOW; return 0;
        }
    }
    g.start_ns=predicted_start(load_bytes,opening ? (struct desk_box){0,0,0,0} : hold,fading,!open_now,touch_px,resident_hit,prestaged);
    if (!maximised && g.start_ns>DESK_GPU_START_NS) { g.reason=DESK_GPU_START; return 0; }
    /* fx-uiperf round 3: and any window whose CPU paths moved sooner here */
    unsigned slot=first_slot(opening,prestaged!=0);
    if ((!resident_hit || load_bytes) && first_ns[0][slot] && first_ns[1][slot]>first_ns[0][slot] && !desk_anim3d_cpu_yield_disabled) {
        g.reason=DESK_GPU_START; return 0;
    }
    /* Round 2: a motion whose strips (and staging) would not be in within
     * DESK_GPU_LOAD_NS of the click, two refreshes to spare, on this machine
     * (uncached uploads: no MTRR range over the heap) keeps the paths of
     * before instead of a late start and a whole-box commit. */
    if (g.start_ns+2u*DESK_FRAME_NS>DESK_GPU_LOAD_NS) { g.reason=DESK_GPU_LOADING; return 0; }
    /* The device now, before the caller chooses the hold: an OPEN the kernel
     * refuses (a client opened after the QUERY, the heap or the engine not
     * available now, the display no longer the desktop's) leaves this motion
     * to round 4's ring hold, whose off-screen rows the 3D heap would have
     * taken. A refusal, never a fault (lose). Its time is the click's turn,
     * before the first frame (the image waits at its start for its strips in
     * any case), and counts in the record's tex_upload_us (start). The OPEN
     * hands the 2D off-screen rows to the 3D heap (savage2d_cache_transfer,
     * a new cache epoch): the hold below keeps none, and the next frame's
     * vram_query learns the epoch before any engine copy. Round 3: the
     * resident strips' device is open already (its epoch learnt then). */
    g.b=b; g.d=d;
    g.open_ns=0;
    if (!open_now) {
        /* Round 5: the 2D path keeps the rows it needs beside the motion's
         * window when its strips still fit after them (its caches stay; an
         * opening motion's strips may then stay resident, keep_opened);
         * otherwise the device takes the whole heap, as round 4. */
        uint32_t keep=keep_fit(d,b,need_rows(d,index),need,NULL);
        e=trace_gpu_open(d,b,keep,need,0,&g.open_ns);
        if (e) { g.reason=e==-EBUSY ? DESK_GPU_BUSY : e==-EACCES ? DESK_GPU_LEASE : DESK_GPU_REFUSED; return 0; }
        g.open=1; g.generation=d->accel_generation; dev_keep=keep;
    }
    g.state=G_PENDING; g.lost=0; g.moved=0; g.opening=opening; g.final=0; g.need=0; g.index=index;
    /* The box whose front-plane pages the motion uses: its image at full
     * size (a close's start, an opening motion's end); the resident strips'
     * rows used already count. */
    g.touch=on; g.touched=resident_hit ? res.touched : 0;
    g.resident=resident_hit;
    if (!resident_hit) { res.client=-1; res.strips=0; res.stale=0; res.touched=0; }
    g.began_ns=g.last_tick_ns=d->now_ns;
    return 1;
}
int desk_anim3d_prepare(struct desktop *d, struct desk_box hold, struct desk_box image, int kind, int index)
{
    if (g.d && g.d!=d) desk_anim3d_end(g.d);
    /* A running motion is replaced (its device goes back); the resident
     * strips' device stays open for this decision. */
    if (g.d==d && g.state!=G_IDLE) desk_anim3d_end(d);
    if (cal.step && g.d==d && g.open) { close_device(); cal.step=0; cal.retry_ns=0; }
    if (!g.d) g.d=d;
    g.reason=DESK_GPU_OFF; g.start_ns=0;
    int was_open=g.d==d && g.open;
    if (prepare(d,hold,image,kind,index)) return 1;
    /* A motion the 3D engine does not carry: the 2D paths need the off-screen
     * rows the resident strips' heap holds. The device goes back now and the
     * compositor learns the new cache epoch before it chooses the hold. */
    if (was_open && g.open && g.state==G_IDLE) {
        close_device();
        if (desk_accel_rows_back) desk_accel_rows_back(d);
    }
    return 0;
}
int desk_anim3d_opening(const struct desktop *d)
{ return g.d==d && g.opening && g.state!=G_IDLE && !g.lost; }
int desk_anim3d_preparing(const struct desktop *d)
{ return g.d==d && !g.lost && g.state!=G_IDLE && (g.state!=G_RUNNING || g.queued); }
void desk_anim3d_start(struct desktop *d)
{
    d->animation.stats.gpu_reason=g.d==d ? g.reason : DESK_GPU_OFF;
    /* the rate the choice was made with (0: none measured) */
    d->animation.stats.gpu_rate_ps=g.d==d && (g.state!=G_IDLE || g.reason!=DESK_GPU_OFF) ? learned_ps : 0;
    d->animation.stats.gpu_start_ns=g.d==d && (g.state!=G_IDLE || g.reason==DESK_GPU_START) ? g.start_ns : 0;
    if (g.d!=d || g.state!=G_PENDING) return;
    d->animation.stats.tex_upload_ns=g.open_ns;   /* the device's opening (prepare) */
    const struct desk_sprite *s=&d->animation.sprite;
    if (!d->animation.active || !s->img || s->slide || s->img_w<=0 || s->img_h<=0) { desk_anim3d_end(d); return; }
    /* A close: the screen shows the window where the image starts (the
     * motion's full-size end: its frame's on-screen part). An opening
     * motion: nothing of it yet. */
    g.drawn=g.opening ? (struct desk_box){0,0,0,0} : d->animation.from;
    if (g.resident) {
        /* Round 3: the resident strips carry this image (the RAM frame they
         * came from is what the screen shows, the image's source): they stay,
         * the stale ones load from the image itself. */
        const struct desk_gpu_backend *b=g.b;
        int n=b->retain(b->ctx,s->img,(uint32_t)s->img_w,(uint32_t)s->img_w,(uint32_t)s->img_h);
        if (n>0 && (unsigned)n==res.strips) {
            g.strips=(unsigned)n; g.need=res.stale&mask_of((unsigned)n);
            g.hashed=res.hashed&mask_of((unsigned)n); memcpy(g.hash,res.hash,sizeof(g.hash));
            g.loaded=g.strips-(unsigned)popcount64(g.need);
            d->animation.stats.resident_strips=g.loaded; d->animation.stats.resident_total=g.strips;
            g.state=g.need || g.touched<g.touch.h ? G_LOADING : G_RUNNING;
        } else { g.resident=0; g.touched=0; }   /* the first frame images it anew (G_PENDING) */
        res.client=-1; res.strips=0; res.stale=0; res.touched=0;
    }
}
uint64_t desk_anim3d_budget_px(const struct desktop *d)
{
    return g.d==d && g.state!=G_IDLE && !g.lost ? UINT64_MAX : 0;
}
int desk_anim3d_async(const struct desktop *d)
{
    return g.d==d && g.state==G_RUNNING && !g.lost && async_seen && g.b && g.b->present_async && g.b->finish;
}
int desk_anim3d_tick(struct desktop *d)
{
    if (g.d!=d) return 0;
    if (g.lost) {
        /* Lost before the image moved (busy, late, a fault while loading):
         * the motion goes on without an image, its hold staging the scene in
         * slices and committing it in one frame (the CPU paths' way for a
         * window above their budget); after it moved: the motion ends now. */
        /* An opening motion lost its 3D path: the change goes now (its
         * remaining frames are whole-window images no CPU frame draws within
         * a refresh), the hold presenting the whole box (lose). */
        int moved=g.moved || g.opening;
        g.lost=0; desk_anim3d_end(d);
        return moved ? -1 : -2;
    }
    if (g.state==G_IDLE) return 0;
    if (!d->animation.active) { desk_anim3d_end(d); return 0; }
    if (g.opening) {
        /* Round 2: the reversed close. Its first half is the CPU's (the fade-in,
         * the image at most a third of its area) while the strips upload; a
         * frame that would be opaque before they are in waits where the image
         * is (the motion's clock held), at most DESK_GPU_LOAD_NS from the
         * click, then the change goes at once (a CPU frame of the whole image
         * would be longer than a refresh). */
        if (g.state==G_RUNNING) return 0;
        struct desk_box nb; int na=256;
        if (desk_animation_place_next(d,&nb,&na) && na<256) return 0;
        if (d->now_ns-g.began_ns>DESK_GPU_LOAD_NS) { set_reason(d,DESK_GPU_LATE); close_device(); desk_hold_gpu_uncover(d); desk_anim3d_end(d); return -1; }
        d->animation.started=d->now_ns>=d->animation.last_age ? d->now_ns-d->animation.last_age : 0;
        struct desk_box b=d->animation.hold.active ? d->animation.hold.box : d->animation.to;
        if (b.w>0 && b.h>0) desk_damage_add(&d->present_damage,(struct desk_box){b.x,b.y,1,1},d->width,d->height);
        return 0;
    }
    /* The image waits at its start while its device opens and its strips
     * upload (a few a frame), and then while the scene behind it is still
     * being staged: once it moves, each refresh's work is the 3D frame and
     * the uncovered rows only, never a staging slice beside a full-size 3D
     * frame (that frame alone takes most of a refresh). The motion's clock
     * does not run (the record's span shows the wait, tex_upload_us the
     * device's work; the staging gate's own allowance, extend_ms, is
     * untouched). Loading beyond DESK_GPU_LOAD_NS: the change goes as on the
     * CPU path; staging beyond it: the motion starts and the gate stages.
     * Round 3: with asynchronous 3D frames the engine draws while the CPU
     * stages (the staging runs after the frame's 3D step), so the image moves
     * as soon as its strips are in: the hold's own gate stages what each
     * frame uncovers first (compositor.c sprite_hold_frame). */
    int async=async_seen && g.b && g.b->present_async && g.b->finish;
    int staging=g.state==G_RUNNING && d->animation.hold.active && desk_hold_pending(d) && !g.moved && !async;
    if (g.state==G_PENDING || g.state==G_LOADING || staging) {
        if (d->now_ns-g.began_ns>DESK_GPU_LOAD_NS) {
            if (staging) { g.moved=1; return 0; }
            set_reason(d,DESK_GPU_LATE); close_device(); desk_anim3d_end(d); return -2;
        }
        g.last_tick_ns=d->now_ns;
        d->animation.started=d->now_ns;
        /* Each refresh runs a frame for the next step (one pixel of the
         * held box presented again: the screen already shows it). */
        struct desk_box b=d->animation.hold.active ? d->animation.hold.box : d->animation.from;
        if (b.w>0 && b.h>0 && !staging) desk_damage_add(&d->present_damage,(struct desk_box){b.x,b.y,1,1},d->width,d->height);
        return 0;
    }
    if (g.state==G_RUNNING) g.moved=1;
    return 0;
}
/* client.c desk_animation_tick, when an opening motion's time is up: its
 * last frame is the whole image at the window's frame, drawn exact by the 3D
 * engine (desk_anim3d_frame), so the screen shows the window there and the
 * hold's commit presents only the rest (desk_hold_gpu_cover). 1: the motion
 * goes on for that frame; 0: it ends now. */
int desk_anim3d_final(struct desktop *d)
{
    if (g.d!=d || !g.opening || g.state!=G_RUNNING || g.lost || !d->animation.active) return 0;
    struct desk_box to=d->animation.to;
    if (g.final==3) {
        /* Queue admission is not completion. Run a small next frame whose
         * initial fence proves the exact copy before the hold may commit. */
        desk_damage_add(&d->present_damage,(struct desk_box){to.x,to.y,1,1},d->width,d->height);
        return 1;
    }
    if (g.final==2 && g.drawn.x==to.x && g.drawn.y==to.y && g.drawn.w==to.w && g.drawn.h==to.h) return 0;
    if (g.final!=1) {
        struct desk_sprite *s=&d->animation.sprite;
        if (!s->img || d->animation.to.w!=s->img_w || d->animation.to.h!=s->img_h) return 0;
        d->animation.box=d->animation.to; s->alpha=256;
        desk_sprite_damage(d);
        d->animation.step++;
        g.final=1;
    }
    return 1;
}
int desk_anim3d_owned(const struct desktop *d, struct desk_box *out)
{
    if (g.d!=d || g.state!=G_RUNNING || g.lost || !d->animation.active || d->animation.hold.preparing) return 0;
    const struct desk_sprite *s=&d->animation.sprite;
    if (!s->img || s->slide || s->alpha<256) return 0;   /* a fade: the CPU blends it over the scene */
    if (d->flip_front || d->flip_frame || d->flip_page || d->saver_active || !d->hw_cursor) return 0;
    struct desk_box b;
    if (!desk_intersect(d->animation.box,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&b)) return 0;
    /* Every opaque frame: a close or minimise only shrinks, and a 3D frame
     * costs less a pixel than the CPU's (scaling and row present), so the
     * CPU takes the image only for the fade (it blends over the scene,
     * which the 3D engine's front plane does not hold), by then a third of
     * the window's area at most. */
    if (out) *out=b;
    return 1;
}
/* compositor.c: the CPU's part of a 3D-drawn pixel for the staging budget
 * beside it: the measured 3D rate (the CPU waits for the engine), or round
 * 3's asynchronous frames: none (the fixed part and the finish's expected
 * wait are desk_anim3d_reserve_ns). */
uint64_t desk_anim3d_rate_ps(const struct desktop *d) { return desk_anim3d_async(d) ? 0 : rate_ps(); }
/* Earliest predicted reuse of the one queued image. This only schedules
 * CPU work: the next frame still executes its real completion fence.
 * Avoid charging both the tail of the preceding GPU image and a complete
 * new image to a single frame when service work can overlap that tail. */
uint64_t desk_anim3d_ready_ns(const struct desktop *d)
{
    if (g.d!=d || !g.queued || g.lost || g.state!=G_RUNNING || !g.drawn.w) return 0;
    uint64_t px=(uint64_t)g.drawn.w*(uint64_t)g.drawn.h;
    return g.last_tick_ns+px*rate_ps()/1000ull+DESK_GPU_FRAME_NS;
}
int desk_anim3d_carried(const struct desktop *d)
{
    if (!d->animation.active) return 0;
    return (g.d==d && g.state==G_RUNNING && !g.lost && g.moved) || d->animation.stats.gpu_reason==DESK_GPU_ON;
}
uint64_t desk_anim3d_reserve_ns(const struct desktop *d)
{
    if (g.d!=d || g.lost) return 0;
    if (desk_anim3d_async(d)) return DESK_GPU_ASYNC_CPU_NS+wait_ns;
    /* Round 4: a cold close or minimise (strips still to load) with
     * asynchronous frames moves as soon as its strips are in, and its hold
     * stages what each moving frame uncovers beside the engine's work
     * (desk_anim3d_tick, compositor.c sprite_stage_after): its waiting frames
     * give their work budget to the strips first (the staging keeps its
     * minimal slice). On the T23 model a cold maximised close started 176 ms
     * after the click with one strip a waiting frame beside 70 ms of staging. */
    if (g.state==G_LOADING && !g.opening && async_seen && g.b && g.b->present_async && g.b->finish) return DESK_GPU_FRAME_WORK_NS;
    return g.state==G_LOADING ? DESK_GPU_WAIT_RESERVE_NS : 0;
}
/* Round 3: the front-plane pages of rows [touched, touched + DESK_GPU_TOUCH_ROWS)
 * of `box` used through a probe (strip 0 drawn at scale one, never
 * presented): the kernel zeroes each page at its first use, so no motion
 * frame pays for it. 0, or the error. */
/* A row's cost: the probe's fill and the kernel's zeroing of its pages. */
static uint64_t touch_row_ns(int32_t w)
{
    uint64_t fill=cal.fill_ps ? cal.fill_ps : DESK_GPU_FILL_PS;
    return (uint64_t)(w>0 ? w : 0)*(fill+4u*DESK_GPU_ZERO_PS_B)/1000ull;
}
/* As many rows (at most DESK_GPU_TOUCH_ROWS) as `budget` ns allow, none below
 * 16 unless that is all that is left. */
static int touch_fit(struct desk_box box, int touched, uint64_t budget)
{
    uint64_t per=touch_row_ns(box.w);
    int left=box.h-touched, rows=per ? (int)(budget/per) : DESK_GPU_TOUCH_ROWS;
    if (rows>DESK_GPU_TOUCH_ROWS) rows=DESK_GPU_TOUCH_ROWS;
    if (rows>left) rows=left;
    return rows>=16 || rows==left ? rows : 0;
}
static int touch_rows_max(const struct desk_gpu_backend *b, struct desk_box box, int *touched, int max)
{
    int rows=box.h-*touched;
    if (rows<=0) return 0;
    if (rows>max) rows=max;
    if (rows<=0) return 0;
    int e=b->probe(b->ctx,box.x,box.y+*touched,box.w,rows);
    if (!e) *touched+=rows;
    return e;
}
/* Round 4 (lead decision 2026-11-22 17:40 item 4): the front-plane pages
 * of `box` made clean by the engine's solid fill (backend clear: Mesa's
 * SAVAGE_CMD_CLEAR, one BCI rectangle fill), queued behind what the client
 * sent before and ahead of its next draw, instead of probe draws whose
 * pages the kernel zeroes with the CPU (21.7 ms of the T23 model's stores
 * for a maximised window). The box is widened to whole pages of whole tiles
 * inside the screen (SuperSavage 32 bpp tiles of 32x16 pixels, 2 KiB:
 * xf86-video-savage 2.3.9 savage_driver.h 253-264, TILEWIDTH_32BPP and
 * TILEHEIGHT; a 4 KiB page holds two of them side by side), so the kernel
 * marks every page it covers clean and zeroes none (savage3d_owner.c
 * mesa_plane_use with a full-mask clear). The pixels it writes outside the
 * image are never shown (no box of the plane outside a drawn image is ever
 * presented). 0 or the error. */
static int clear_box(const struct desk_gpu_backend *b, const struct desktop *d, struct desk_box box)
{
    int32_t x0=box.x&~63, y0=box.y&~15, x1=(box.x+box.w+63)&~63, y1=(box.y+box.h+15)&~15;
    if (x0<0) x0=0;
    if (y0<0) y0=0;
    if (x1>(int32_t)d->width) x1=(int32_t)d->width;
    if (y1>(int32_t)d->height) y1=(int32_t)d->height;
    if (x1<=x0 || y1<=y0) return 0;
    return b->clear(b->ctx,x0,y0,x1-x0,y1-y0);
}
static void load_step(struct desktop *d, uint64_t frame_begin)
{
    const struct desk_gpu_backend *b=g.b;
    uint64_t t0=clock_ns(d);
    int e=0;
    uint64_t until=frame_begin && frame_begin<=t0 ? frame_begin+DESK_GPU_FRAME_WORK_NS : t0+DESK_GPU_LOAD_SLICE_NS;
    /* The compositor reserved outside repaint work and elapsed overhead.
     * Texture loading shares that same residual preparation budget. */
    const struct desk_hold *hold=&d->animation.hold;
    if (hold->preparing && d->time_ns && hold->stage_deadline_ns<until) until=hold->stage_deadline_ns;
    if (d->time_ns && t0>=until) return;
    if (g.state==G_PENDING) {
        /* The device is open (prepare: the kernel reserved the 3D heap from
         * the desktop's 2D off-screen rows, wrote its guard pages and started
         * the verifier; Mesa's context). The image the motion took becomes its
         * strip grid. */
        const struct desk_sprite *s=&d->animation.sprite;
        int n=trace_gpu_image(d,b,s->img,(uint32_t)s->img_w,(uint32_t)s->img_w,(uint32_t)s->img_h,0);
        if (n<=0) {
            e=n<0 ? n : -EINVAL;
            if (e==-ENOSPC) { set_reason(d,DESK_GPU_MEMORY); close_device(); g.lost=1; return; }
        } else { g.strips=(unsigned)n; g.loaded=0; g.need=mask_of((unsigned)n); g.state=G_LOADING; g.hashed=0; }
        /* No strip in this frame: the change's first frame carries its own
         * work (a minimise's taskbar, the first staging slice). */
    } else {
        /* Strips while the frame's work budget lasts, at least one (each is
         * one 512x64 texture, 128 KiB: Mesa's texstore and tiling, and one
         * kernel transfer into the card heap, write-combined since round 2):
         * a strip more only when the last one's time still fits. Round 3:
         * the strips still needed (the resident ones are in), then the image
         * box's front-plane pages, as many rows as the budget allows. */
        uint64_t last=0;
        const struct desk_sprite *img=&d->animation.sprite;
        while (!e && g.need) {
            unsigned k=0; while (!(g.need>>k&1u)) k++;
            uint64_t s0=clock_ns(d);
            /* Round 5: a resident strip marked stale whose texels are those
             * already loaded is not uploaded again (strip_hash). Only a strip
             * with a hash is hashed: a cold motion's uploads cost no hashing
             * (its strips get theirs when the idle turns load them, resident_step). */
            int known=(g.hashed>>k&1u)!=0;
            uint64_t hash=known ? strip_hash(img->img,(uint32_t)img->img_w,(uint32_t)img->img_w,(uint32_t)img->img_h,k) : 0;
            if (known && g.hash[k]==hash) {
                g.need&=~(1ull<<k); g.loaded++; d->animation.stats.resident_strips++;
                if (clock_ns(d)>until) break;
                continue;
            }
            e=trace_gpu_load(d,b,k,0,NULL);
            if (e) break;
            g.need&=~(1ull<<k); g.loaded++; g.queued=1;
            if (known) g.hash[k]=hash;
            last=clock_ns(d)-s0;
            if (clock_ns(d)+last>until) break;
        }
        /* Round 4: a cold motion (the device not resident) has its image
         * box's front plane filled by the engine in one queued request, after
         * its strips (a transfer waits for the engine to be idle first). */
        if (!e && !g.need && g.touch.w>0 && g.touched<g.touch.h && b->clear) {
            e=clear_box(b,d,(struct desk_box){g.touch.x,g.touch.y+g.touched,g.touch.w,g.touch.h-g.touched});
            if (!e) { g.touched=g.touch.h; g.queued=1; d->animation.stats.gpu_clears++; }
        }
        while (!e && !b->clear && !g.need && g.touch.w>0 && g.touched<g.touch.h && clock_ns(d)<until) {
            int rows=touch_fit(g.touch,g.touched,until-clock_ns(d));
            if (!rows) break;
            e=touch_rows_max(b,g.touch,&g.touched,rows);
            if (!e) g.queued=1;
        }
        if (!e && !g.need && (g.touch.w<=0 || g.touched>=g.touch.h)) g.state=G_RUNNING;
    }
    uint64_t spent=clock_ns(d)-t0;
    d->animation.stats.tex_upload_ns+=spent;
    if (hold->preparing) d->animation.hold.frame_stage_ns+=spent;
    if (e) lose(d,e);
}
void desk_anim3d_frame(struct desktop *d, uint64_t frame_begin)
{
    if (g.d!=d || g.state==G_IDLE || g.lost) return;
    if (!d->animation.active || !d->animation.sprite.img) { desk_anim3d_end(d); return; }
    if (g.state!=G_RUNNING) { load_step(d,frame_begin); return; }
    if (d->animation.hold.preparing) return;
    struct desk_box q;
    if (!desk_anim3d_owned(d,&q)) {
        /* An opening motion's fade-in: the CPU draws it. A close's fade:
         * the image never becomes opaque again, so the device goes back now
         * and the 2D engine gets its off-screen rows again. */
        if (g.opening) return;
        if (g.drawn.w>0 || g.reason==DESK_GPU_ON) desk_anim3d_end(d);
        return;
    }
    int exact=g.final==1;
    if (!exact && q.x==g.drawn.x && q.y==g.drawn.y && q.w==g.drawn.w && q.h==g.drawn.h) return;   /* on the screen already */
    uint64_t t0=clock_ns(d);
    const struct desk_gpu_backend *b=g.b;
    /* Round 2: an opening motion's last frame, the image at scale one with
     * nearest sampling: exactly the window's pixels. */
    int e=exact ? (b->draw_exact ? b->draw_exact(b->ctx,q.x,q.y,q.w,q.h) : -EOPNOTSUPP) : b->draw(b->ctx,q.x,q.y,q.w,q.h);
    /* Round 3: the copy queued behind the draw where the kernel can (one
     * frame in flight); the next frame's first access to the screen finishes
     * it (desk_anim3d_fence). Only while the next frame is a 3D frame too: the
     * last one before the CPU's fade completes in its own frame. An opening
     * motion's exact copy may queue too, with a separate completion state:
     * the hold stays until the next frame's fence confirms its pixels. */
    struct desk_box nb; int na=256;
    int last=!g.opening && desk_animation_place_next(d,&nb,&na) && na<256;
    int queued=0;
    if (!e) {
        if (b->present_async && b->finish && !last) { int r=b->present_async(b->ctx,q.x,q.y,q.x+q.w,q.y+q.h); if (r<0) e=r; else queued=r>0; }
        else e=b->present(b->ctx,q.x,q.y,q.x+q.w,q.y+q.h);
    }
    uint64_t spent=clock_ns(d)-t0, px=(uint64_t)q.w*(uint64_t)q.h;
    DESK_TRACE(d,DT_GPU,2,t0,t0+spent,q.x,q.y,q.w,q.h,exact,queued,e);
    if (e) {
        /* What the 3D engine did not show is the CPU's: composed (the image
         * by the CPU path now) and presented in this frame. */
        g.drawn=(struct desk_box){0,0,0,0};
        lose(d,e);
        desk_present_now(d,q);
        return;
    }
    g.queued=queued;
    if (!last) async_seen=queued;
    g.drawn=q;
    g.final=exact ? (queued ? 3 : 2) : 0;   /* exact is complete only after its fence */
    set_reason(d,DESK_GPU_ON);
    __typeof__(d->animation.stats) *a=&d->animation.stats;
    a->gpu_frames++;
    if (queued) a->gpu_async++;
    if (spent>a->gpu_ns_max) a->gpu_ns_max=spent;
    if (px>a->gpu_px_max) a->gpu_px_max=px;
    if (px>=65536u && d->time_ns && !queued) {
        /* a pixel's part: the frame's fixed part (its requests, Mesa's
         * submission) is DESK_GPU_FRAME_NS apart (round 3: a queued frame's
         * engine time is learnt at its finish) */
        uint64_t sample=(spent>DESK_GPU_FRAME_NS ? spent-DESK_GPU_FRAME_NS : 0)*1000ull/px;
        learned_ps=learned_ps ? (learned_ps*3u+sample)/4u : sample;
    }
    g.last_tick_ns=t0;
}
/* Round 3: what a 3D frame, a load or a probe left queued completes and the
 * engine goes back to the 2D owner before the desktop's next CPU access to
 * the screen (anim3d.h desk_anim3d_fence). */
uint64_t desk_anim3d_fence(struct desktop *d)
{
    if (g.d!=d || !g.open || !g.queued || !g.b) return 0;
    const struct desk_gpu_backend *b=g.b;
    g.queued=0;
    if (!b->finish) return 0;   /* the backend presents synchronously */
    uint64_t t0=clock_ns(d);
    int e=b->finish(b->ctx);
    uint64_t spent=clock_ns(d)-t0;
    DESK_TRACE(d,DT_GPU,3,t0,t0+spent,e);
    int exact_complete=!e && g.final==3;
    if (exact_complete) g.final=2;
    if (g.state==G_RUNNING && d->animation.active) {
        __typeof__(d->animation.stats) *a=&d->animation.stats;
        if (spent>a->gpu_wait_ns_max) a->gpu_wait_ns_max=spent;
        wait_ns=wait_ns ? (wait_ns*3u+spent)/4u : spent;
    }
    if (e) {
        if (g.state!=G_IDLE) lose(d,e);
        else (void)resident_fail(e);
    }
    /* Finish the exact frame's hold in this redraw, after completion and
     * before its commit. Waiting for another loop sample would publish an
     * extra unchanged playback frame. */
    /* A failed fence likewise resolves the lost-image state before this
     * redraw uses RAM or the hold. Otherwise it can publish one frame of
     * the old frozen underlay over the failed exact copy. */
    if (exact_complete || e) desk_animation_tick(d);
    return spent;
}
/* ---- round 3: the resident strips (anim3d.h) ---- */
void desk_anim3d_ram_changed(struct desktop *d, struct desk_box b)
{
    if (g.d!=d || res.client<0 || !res.strips) return;
    struct desk_box in;
    if (!desk_intersect(b,res.frame,&in)) return;
    res.changed_ns=clock_ns(d);
    uint32_t t=strip_w((uint32_t)res.frame.w), cols=((uint32_t)res.frame.w+t-1u)/t;
    /* A strip's texture repeats its neighbours' edge rows (the seam rows):
     * an image row y belongs to strip rows (y-62)/62 .. (y+1)/62. */
    int y0=in.y-res.frame.y-1, y1=in.y+in.h-res.frame.y;   /* [y0, y1] image rows, one more each side */
    if (y0<0) y0=0;
    uint32_t r0=(uint32_t)y0/DESK_GPU_STRIP_INNER, r1=(uint32_t)y1/DESK_GPU_STRIP_INNER;
    uint32_t c0=(uint32_t)(in.x-res.frame.x)/t, c1=(uint32_t)(in.x+in.w-1-res.frame.x)/t;
    for (uint32_t r=r0;r<=r1;r++) for (uint32_t c=c0;c<=c1 && c<cols;c++) {
        uint32_t k=r*cols+c;
        if (k<res.strips) res.stale|=1ull<<k;
    }
}
/* Round 5: the strips' window lost the focus (to a window that is not
 * maximised, whose drag follows, or to no window) but stays on the screen as
 * it was imaged, and the device leaves the 2D path the rows it needs: the
 * device stays, without loads (other windows may cover the window now; what
 * they change of it marks its strips stale through the RAM frame), so a
 * close of that window, also without the focus (taskbar, keyboard, the
 * program itself), starts at once. */
static int sticky(const struct desktop *d)
{
    if (!dev_keep || res.client<0 || res.client>=DESK_CLIENTS || !res.strips || d->animation.active || d->saver_active ||
        d->flip_front || d->flip_page || d->v3_lease_state || !d->hw_cursor || d->pixels!=res.pixels) return 0;
    const struct desk_client *c=&d->clients[res.client];
    struct desk_box on;
    if (!c->window || c->window_id!=res.window_id || !c->zoomed || c->collapsed || c->minimized || !desk_scene_visible(d,c) ||
        !desk_intersect(c->frame,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&on) ||
        on.x!=res.frame.x || on.y!=res.frame.y || on.w!=res.frame.w || on.h!=res.frame.h) return 0;
    return need_rows(d,res.client)<=dev_keep;
}
static void nofit_record(uint32_t keep, uint32_t texture, uint32_t need)
{
    char line[160];
    int n=snprintf(line,sizeof(line),"[desktop] anim3d resident nofit keep_rows=%u texture=%u need=%u count=%llu\n",keep,texture,
                   heap_need(need),(unsigned long long)nofit_count);
    if (n>0) (void)!write(STDERR_FILENO,line,(size_t)n<sizeof(line) ? (size_t)n : sizeof(line)-1u);
}
/* One idle step of the resident strips: 0 nothing done (the cache step may
 * run in the rows the device leaves to the 2D path, round 5), 1 work done,
 * 2 the device opened or closed (the compositor learns the cache epoch). */
static int resident_step(struct desktop *d, const struct desk_gpu_backend *b, uint64_t now)
{
    struct desk_box frame;
    int c=b->retain && b->finish ? candidate(d,&frame) : -1;
    int mine=g.d==d && g.open && g.state==G_IDLE;
    if (mine && g.generation!=d->accel_generation) { close_device(); return 2; }   /* the mode changed: a new device later */
    if (c<0) {
        if (mine && sticky(d)) { res.parked=1; return 0; }
        if (mine) { close_device(); return 2; }
        return 0;
    }
    /* Round 5: the parked window has the focus again (its raise recomposed
     * it, marking its strips stale): prepared at once, as a window that just
     * gained the focus (round 4 item 5), without the quiet time. */
    if (res.parked) { res.parked=0; if (mine && c==res.client) { res.changed_ns=0; res.fresh=1; } }
    /* Round 5 (lead decision 2026-11-22 21:25 item 1): the 2D path needs more
     * rows than the open device leaves it (a window appeared or grew): the
     * device gives them back now, and opens again below in a later turn with
     * them left, if the strips still fit after them. */
    uint32_t keep=need_rows(d,c);
    if (mine && keep>dev_keep) { close_device(); return 2; }
    /* Round 4 item 1: evicted for the 2D path's off-screen memory, they are
     * built again in the first idle turn that path no longer holds it: no
     * window moving and page 1 not shown (a page 1 kept placed for the next
     * move is a cache, which the device's OPEN takes back as EXA's
     * exaOffscreenAlloc evicts a removable area). */
    if (evicted.pending) {
        if (d->drag>=0 || d->flip_front || d->copy_pending || d->move_damage.count) return 0;
        evicted.pending=0;
    }
    /* Round 4 (lead decision 2026-11-22 17:40 item 5): a maximised window
     * that just appeared (after its first present: candidate needs it in the
     * scene) or gained the focus is prepared at once: no quiet time before
     * its device opens and its strips load (a close right after it appeared,
     * or of a window the close button's press focused, would otherwise start
     * about 120 ms late). Its later changes still wait for the quiet time. */
    if (!desk_anim3d_prepare_round3 && (c!=res.seen_client || d->clients[c].window_id!=res.seen_id)) {
        res.seen_client=c; res.seen_id=d->clients[c].window_id; res.changed_ns=0;
    }
    if (!mine) {
        if (g.d && g.d!=d) return 0;
        /* A window that changed since it became the candidate has been quiet
         * a moment (or a refused OPEN is asked again after that time). */
        if (res.changed_ns && now-res.changed_ns<DESK_GPU_WARM_QUIET_NS) return 0;
        uint32_t need=b->texture_need((uint32_t)frame.w,(uint32_t)frame.h);
        /* Round 5: a layout already found too small for these strips beside
         * these rows is not asked again until one of them changes. */
        if (nofit.valid && nofit.keep==keep && nofit.w==(uint32_t)frame.w && nofit.h==(uint32_t)frame.h &&
            nofit.generation==d->accel_generation) return 0;
        uint32_t texture=0;
        int e=b->query(b->ctx,d->width,d->height,d->accel_generation,0,&texture);
        if (!e) heap_bytes=texture;
        if (e || need>texture) return 0;
        uint32_t part=0;
        if (keep && keep_fit(d,b,keep,need,&part)!=keep) {
            /* The strips do not fit the card heap the 2D path's rows leave:
             * they are not loaded, and this window's close starts cold (its
             * motion opens the device with the whole heap, prepare). */
            nofit=(__typeof__(nofit)){keep,(uint32_t)frame.w,(uint32_t)frame.h,d->accel_generation,part,1};
            nofit_count++;
            nofit_record(keep,part,need);
            return 0;
        }
        nofit.valid=0;
        g.d=d; g.b=b;
        e=trace_gpu_open(d,b,keep,need,1,NULL);
        if (e) { res.changed_ns=now; return 0; }   /* refused (a game, the heap): asked again after the quiet time */
        g.open=1; g.generation=d->accel_generation; res.client=-1; dev_keep=keep;
    }
    if (res.client!=c || res.pixels!=d->pixels || res.frame.x!=frame.x || res.frame.y!=frame.y ||
        res.frame.w!=frame.w || res.frame.h!=frame.h) {
        /* The window's image from the RAM frame (what the screen shows), a
         * new grid: every strip to load, every row's plane pages to use. */
        int n=trace_gpu_image(d,b,d->pixels+(size_t)frame.y*d->width+(size_t)frame.x,d->width,(uint32_t)frame.w,(uint32_t)frame.h,1);
        if (n<=0) return resident_fail(n<0 ? n : -EINVAL);
        res.client=c; res.frame=frame; res.pixels=d->pixels; res.strips=(unsigned)n; res.stale=mask_of((unsigned)n);
        res.window_id=d->clients[c].window_id; res.hashed=0;
        /* round 4: the loads start at the next turn; a change of the RAM frame
         * over it from now on marks strips stale and waits for the quiet time */
        res.touched=0; res.changed_ns=desk_anim3d_prepare_round3 ? now : 0;
        return mine ? 1 : 2;
    }
    if (!res.stale && res.touched>=res.frame.h) {
        /* An exact opening frame can leave valid retained textures without
         * fingerprints (cold uploads intentionally do not hash). Seed the
         * missing hashes while idle, from the proven matching RAM frame.
         * Otherwise the next focus invalidation reloads every strip simply
         * because it has no old hash to compare, even when texels match. */
        uint64_t missing=mask_of(res.strips)&~res.hashed;
        uint64_t until=clock_ns(d)+DESK_GPU_WARM_SLICE_NS;
        const uint32_t *src=d->pixels+(size_t)res.frame.y*d->width+(size_t)res.frame.x;
        int did=0;
        while (missing && clock_ns(d)<until) {
            unsigned k=0; while (!(missing>>k&1u)) k++;
            res.hash[k]=strip_hash(src,d->width,(uint32_t)res.frame.w,(uint32_t)res.frame.h,k);
            res.hashed|=1ull<<k; missing&=~(1ull<<k); did=1;
        }
        res.fresh=0; return did;
    }
    /* Round 5: nothing loads while the Start menu is open (it covers part of
     * the window in the RAM frame; its strips there are stale already and load
     * once it closed and the window was quiet). */
    if (d->menu_open && !desk_anim3d_keep_disabled) return 0;
    if (res.changed_ns && now-res.changed_ns<DESK_GPU_WARM_QUIET_NS && !res.fresh) return 0;   /* the window is painting: later */
    uint64_t t0=clock_ns(d), until=t0+DESK_GPU_WARM_SLICE_NS;
    int did=0, e=0;
    const uint32_t *src=d->pixels+(size_t)res.frame.y*d->width+(size_t)res.frame.x;
    while (!e && res.stale && clock_ns(d)<until) {
        unsigned k=0; while (!(res.stale>>k&1u)) k++;
        /* Round 5: unchanged texels are not uploaded again (strip_hash). */
        uint64_t hash=strip_hash(src,d->width,(uint32_t)res.frame.w,(uint32_t)res.frame.h,k);
        if ((res.hashed>>k&1u) && res.hash[k]==hash) { res.stale&=~(1ull<<k); did=1; continue; }
        e=trace_gpu_load(d,b,k,1,NULL);
        if (!e) {
            res.stale&=~(1ull<<k); did=1; g.queued=1; res.hash[k]=hash; res.hashed|=1ull<<k;
        }
    }
    /* Round 4 item 4: the frame's front plane filled by the engine, queued
     * (finished below) after the strips. */
    if (!e && !res.stale && res.touched<res.frame.h && b->clear && clock_ns(d)<until) {
        e=clear_box(b,d,(struct desk_box){res.frame.x,res.frame.y+res.touched,res.frame.w,res.frame.h-res.touched});
        if (!e) { res.touched=res.frame.h; did=1; g.queued=1; }
    }
    while (!e && !b->clear && !res.stale && res.touched<res.frame.h && clock_ns(d)<until) {
        int rows=touch_fit(res.frame,res.touched,until-clock_ns(d));
        if (!rows) break;
        e=touch_rows_max(b,res.frame,&res.touched,rows);
        if (!e) { did=1; g.queued=1; }
    }
    if (e) return resident_fail(e);
    /* The engine goes back to the 2D owner before the desktop draws again. */
    if (did) (void)desk_anim3d_fence(d);
    return did ? 1 : mine ? 0 : 2;
}
/* Round 4 (lead decision 2026-11-22 17:40 item 1, anim3d.h): the resident
 * strips give their video memory back as soon as the 2D path needs off-screen
 * memory, as EXA's off-screen manager evicts removable areas when an
 * allocation does not fit (xorg-server 1.7.7 exa/exa_offscreen.c 165-280
 * exaOffscreenAlloc: exaFindAreaToEvict 92- picks the cheapest areas,
 * ExaOffscreenKickOut 65-69 calls their owner's save callback and frees
 * them). Nothing is saved: the strips are a copy of the RAM
 * frame and are built again in an idle turn (resident_step). Only an idle
 * device (no motion, no calibration) is evicted. 1: closed (the caller
 * learns the new cache epoch at once). */
int desk_anim3d_evict(struct desktop *d)
{
    if (desk_anim3d_evict_disabled || g.d!=d || !g.open || g.state!=G_IDLE || cal.step) return 0;
    uint64_t t0=clock_ns(d);
    close_device();
    uint64_t spent=clock_ns(d)-t0;
    evicted.count++; evicted.close_ns+=spent; evicted.at_ns=t0; evicted.pending=1;
    char line[96];
    int n=snprintf(line,sizeof(line),"[desktop] anim3d evict close_us=%llu count=%llu\n",(unsigned long long)(spent/1000u),
                   (unsigned long long)evicted.count);
    if (n>0) (void)!write(STDERR_FILENO,line,(size_t)n<sizeof(line) ? (size_t)n : sizeof(line)-1u);
    return 1;
}
uint64_t desk_anim3d_evictions(void) { return evicted.count; }
/* Round 4 item 1 (input.c desk_focus): the focus left the maximised window
 * whose strips are resident for a window that is not maximised (a press on
 * another window, whose drag may follow and wants page 1 or a banded move's
 * staging rows): the strips serve nothing any more and
 * give their video memory back in the input's turn, before the frame of that
 * press, instead of at the next idle turn or in the first move frame (whose
 * phase the device's CLOSE would push against the beam). A focus moving to
 * another maximised window keeps the device (its strips imaged again in an
 * idle turn); the Start menu keeps it (candidate: menu_focus). */
void desk_anim3d_focus(struct desktop *d)
{
    if (g.d!=d || !g.open || g.state!=G_IDLE || cal.step || res.client<0) return;
    /* Round 5: a device that leaves the 2D path its rows is not in the way of
     * the drag that may follow (its staging rows are there): it stays for the
     * window, which keeps its strips without loading (resident_step, sticky). */
    if (dev_keep) return;
    /* A window took the focus (no focus at all: the Start menu opening, which
     * gives it back, or the desktop clicked: the idle turn decides) from a
     * window that stays on the screen: a minimised or closing window hands
     * the focus on before its motion begins, which takes the strips over. */
    if (d->focus<0 || candidate(d,NULL)>=0 || res.client>=DESK_CLIENTS) return;
    const struct desk_client *was=&d->clients[res.client];
    if (!was->window || was->minimized || d->animation.active) return;
    if (desk_anim3d_evict(d) && desk_accel_rows_back) desk_accel_rows_back(d);
}
/* ---- the calibration (anim3d.h DESK_GPU_PROBE_FIXED_NS) ---- */
/* The largest window on the screen whose close or minimise the 3D path
 * would carry (its box above the CPU image budget): its frame's on-screen
 * part is the probe's box. */
static int cal_window(struct desktop *d, struct desk_box *out)
{
    uint64_t budget=desk_sprite_budget_px(d), best=0;
    struct desk_box screen={0,0,(int32_t)d->width,(int32_t)d->height};
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (!desk_scene_visible(d,c) || c->collapsed) continue;
        struct desk_box outer=desk_outer(c), b;
        if ((uint64_t)outer.w*(uint64_t)outer.h<=budget || !desk_intersect(c->frame,screen,&b)) continue;
        uint64_t px=(uint64_t)b.w*(uint64_t)b.h;
        if (px>best) { best=px; *out=b; }
    }
    return best>0;
}
/* The probe's image: one strip of the window (sdk/mesa/compositor.h: 512
 * texels wide at most, 62 image rows). */
static uint32_t probe_w(int32_t w) { return w<512 ? (uint32_t)w : 512u; }
static uint32_t probe_h(int32_t h) { return h<62 ? (uint32_t)h : 62u; }
static void cal_record(const char *result, int error, uint64_t probe_ns)
{
    char line[384];
    uint64_t px=(uint64_t)cal.box.w*(uint64_t)cal.box.h;
    /* fx-animsmooth: sample= the samples in, sample_open_us/sample_upload_ps_b
     * this sample's own figures; open_us, fill_ps, upload_ps_b the best */
    int n=snprintf(line,sizeof(line),"[desktop] anim3d calibrate box=%dx%d px=%llu open_us=%llu probe_us=%llu fill_ps=%llu "
        "rate_ps=%llu result=%s error=%d load_us=%llu upload_ps_b=%llu sample=%u sample_open_us=%llu sample_upload_ps_b=%llu\n",
        cal.box.w,cal.box.h,(unsigned long long)px,
        (unsigned long long)(cal.open_ns/1000u),(unsigned long long)(probe_ns/1000u),(unsigned long long)cal.fill_ps,
        (unsigned long long)learned_ps,result,error,(unsigned long long)(cal.load_ns/1000u),(unsigned long long)cal.upload_ps_b,
        cal.samples,(unsigned long long)(cal.sample_open_ns/1000u),(unsigned long long)cal.sample_upload_ps_b);
    if (n>0) (void)!write(STDERR_FILENO,line,(size_t)n<sizeof(line) ? (size_t)n : sizeof(line)-1u);
}
/* A refused request: a game or another client has the device, or the
 * display is not the desktop's (later again); anything else after OPEN
 * is a fault (no 3D path this session, as for a motion's). */
static int cal_fail(int e)
{
    close_device();
    cal.step=0;
    if (e==-EACCES || e==-EBUSY) { cal.retry_ns=0; cal_record(e==-EBUSY ? "busy" : "refused",e,0); return 2; }
    disabled=1;
    cal_record("fault",e,0);
    return 2;
}
int desk_anim3d_idle(struct desktop *d, uint64_t now)
{
    if (disabled) {
        if (g.d==d && g.open && g.state==G_IDLE) { close_device(); return 2; }
        return 0;
    }
    if (g.d && g.d!=d && g.state!=G_IDLE) return 0;
    if (g.d==d && g.state!=G_IDLE) return 0;   /* a motion has the 3D path */
    const struct desk_gpu_backend *b=backend();
    if (!b || !b->query || !b->open || !b->image || !b->load || !b->probe || !b->close || !b->texture_need) return 0;
    /* fx-animsmooth: another sample while fewer than DESK_GPU_CAL_SAMPLES are
     * in, DESK_GPU_CAL_AGAIN_NS after the last, never over the resident
     * strips' device (its strips would be lost) */
    int again=cal.fill_ps && cal.samples<DESK_GPU_CAL_SAMPLES && (cal.step || (now>=cal.again_ns && !(g.d==d && g.open)));
    if ((cal.fill_ps && !again) || cal.failures>=DESK_GPU_CAL_TRIES) {
        /* Round 3: the resident strips of the focused maximised window. */
        if (!cal.fill_ps || d->animation.active || d->animation.hold.active) return 0;
        return resident_step(d,b,now);
    }
    if (cal.step && (d->animation.active || d->animation.hold.active || g.d!=d || !g.open)) {
        /* a motion began (it closed the device or will): later again */
        int was=g.d==d && g.open;
        if (was) close_device();
        cal.step=0; cal.retry_ns=0;
        return was ? 2 : 0;
    }
    uint64_t t0=clock_ns(d);
    if (!cal.step) {
        if (now<cal.retry_ns || !d->time_ns || !d->accel || !d->hw_cursor || !d->pixels || d->saver_active ||
            d->flip_front || d->flip_page || d->animation.active || d->animation.hold.active) return 0;
        struct desk_box box;
        if (!cal_window(d,&box)) return 0;
        uint32_t texture=0;
        int e=b->query(b->ctx,d->width,d->height,d->accel_generation,0,&texture);
        if (!e && b->texture_need(probe_w(box.w),probe_h(box.h))>texture) e=-ENOSPC;
        if (e) { cal.retry_ns=now+DESK_GPU_CAL_RETRY_NS; return 0; }
        heap_bytes=texture;
        if (g.d && g.d!=d) desk_anim3d_end(g.d);
        if (g.d==d && g.open) close_device();   /* (a resident device: none before the calibration) */
        g.d=d; g.b=b; g.state=G_IDLE; g.lost=0;
        cal.box=box; cal.touched=0;
        e=trace_gpu_open(d,b,0,b->texture_need(probe_w(cal.box.w),probe_h(cal.box.h)),2,&cal.sample_open_ns);
        if (!cal.samples) cal.open_ns=cal.sample_open_ns;
        if (e) {
            /* never a fault: the kernel's OPEN refusal (as a motion's) */
            cal.failures++; cal.retry_ns=now+DESK_GPU_CAL_RETRY_NS;
            cal_record("open-refused",e,0);
            return 1;
        }
        g.open=1; g.generation=d->accel_generation; cal.step=1;
        return 2;   /* round 3: the rows are the 3D heap now (the epoch learnt at once) */
    }
    if (cal.step==1) {
        /* One strip of the window as the screen shows it (the RAM frame),
         * its upload timed (round 2: the start a motion would have). */
        const uint32_t *pixels=d->pixels+(size_t)cal.box.y*d->width+(size_t)cal.box.x;
        int n=trace_gpu_image(d,b,pixels,d->width,probe_w(cal.box.w),probe_h(cal.box.h),2);
        int e=n<=0 ? (n<0 ? n : -EINVAL) : trace_gpu_load(d,b,0,2,&cal.load_ns);
        if (e) return cal_fail(e);
        g.queued=1;
        uint32_t bytes=b->texture_need(probe_w(cal.box.w),probe_h(cal.box.h));
        cal.sample_upload_ps_b=bytes ? cal.load_ns*1000ull/bytes : 0;
        if (!cal.samples) cal.upload_ps_b=cal.sample_upload_ps_b;
        cal.step=2;
        return 1;
    }
    if (cal.step==2) {
        /* Round 3: the box's front-plane pages used first, untimed, a slice
         * of rows a turn: the kernel zeroes each at its first use (every
         * client's planes are zeroed lazily), which is no part of the fill
         * the probe measures. */
        int e;
        if (b->clear) {
            /* round 4 item 4: the engine's solid fill, finished by the next
             * idle turn's fence before the timed probe */
            e=clear_box(b,d,cal.box);
            if (!e) cal.touched=cal.box.h;
        } else {
            int rows=touch_fit(cal.box,cal.touched,DESK_GPU_WARM_SLICE_NS);
            e=touch_rows_max(b,cal.box,&cal.touched,rows ? rows : 16);
        }
        if (e) return cal_fail(e);
        g.queued=1;
        if (cal.touched>=cal.box.h) cal.step=3;
        return 1;
    }
    t0=clock_ns(d);
    int e=b->probe(b->ctx,cal.box.x,cal.box.y,cal.box.w,cal.box.h);
    uint64_t spent=clock_ns(d)-t0, px=(uint64_t)cal.box.w*(uint64_t)cal.box.h;
    if (e) return cal_fail(e);
    close_device();
    cal.step=0;
    uint64_t fill=(spent>DESK_GPU_PROBE_FIXED_NS ? spent-DESK_GPU_PROBE_FIXED_NS : 0)*1000ull/px;
    if (!fill) fill=1u;
    /* fx-animsmooth: the best of the samples (anim3d.h DESK_GPU_CAL_SAMPLES) */
    if (!cal.samples || fill<cal.best_fill_ps) cal.best_fill_ps=fill;
    if (!cal.samples || cal.sample_open_ns<cal.best_open_ns) cal.best_open_ns=cal.sample_open_ns;
    if (!cal.samples || (cal.sample_upload_ps_b && cal.sample_upload_ps_b<cal.best_upload_ps_b)) cal.best_upload_ps_b=cal.sample_upload_ps_b;
    cal.samples++;
    cal.again_ns=now+DESK_GPU_CAL_AGAIN_NS;
    cal.fill_ps=cal.best_fill_ps; cal.open_ns=cal.best_open_ns; cal.upload_ps_b=cal.best_upload_ps_b;
    /* the frames' rate: the calibration's, or what the 3D frames measured
     * since when that is lower (a later, undisturbed sample) */
    if (!learned_ps || cal.fill_ps+DESK_GPU_COPY_PS<learned_ps) learned_ps=cal.fill_ps+DESK_GPU_COPY_PS;
    cal_record("ok",0,spent);
    return 2;
}
