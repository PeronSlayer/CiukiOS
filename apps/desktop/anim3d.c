/* fx-anim3d: large window animations through the 3D engine (anim3d.h,
 * docs/design/window-animations.md section 15). Integer code: the floating
 * point of the 3D path is Mesa's (sdk/mesa/compositor.c).
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "anim3d.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

const struct desk_gpu_backend *desk_gpu_backend_override;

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
} g;
static int disabled;            /* a 3D fault: the CPU paths for the rest of the session */
static uint64_t learned_ps;     /* this machine's 3D frame time a drawn pixel, smoothed */
/* The calibration (anim3d.h DESK_GPU_PROBE_FIXED_NS): its device is g's
 * (g.open, g.b, g.d) while g.state stays G_IDLE. */
static struct {
    int step, failures;         /* step 1: open, 2: the strip loaded */
    uint64_t retry_ns, open_ns, fill_ps;
    struct desk_box box;        /* the probe's: the window's frame on the screen */
} cal;

static const char *const reason_names[]={"off","on","unavailable","refused","memory","slow","busy","lease","yield",
    "fault","disabled","late","cursor","uncalibrated"};
const char *desk_anim3d_reason_name(unsigned r)
{ return r<sizeof(reason_names)/sizeof(reason_names[0]) ? reason_names[r] : "off"; }
static const struct desk_gpu_backend *backend(void)
{
    if (desk_gpu_backend_override) return desk_gpu_backend_override;
    return &desk_gpu_mesa ? &desk_gpu_mesa : NULL;
}
static uint64_t clock_ns(const struct desktop *d) { return d->time_ns ? d->time_ns() : d->now_ns; }
static uint64_t rate_ps(void) { return learned_ps>DESK_GPU_PIXEL_PS/4u ? learned_ps : DESK_GPU_PIXEL_PS; }
static void set_reason(struct desktop *d, unsigned r)
{
    g.reason=r;
    if (d) d->animation.stats.gpu_reason=r;
}
static void close_device(void)
{
    if (g.open && g.b && g.b->close) g.b->close(g.b->ctx);
    g.open=0;
}
void desk_anim3d_reset(void)
{
    close_device();
    memset(&g,0,sizeof(g));
    memset(&cal,0,sizeof(cal));
    disabled=0; learned_ps=0;
}
void desk_anim3d_end(struct desktop *d)
{
    if (g.d!=d) return;
    close_device();
    /* A motion takes over a calibration's device: it starts again later. */
    if (cal.step) { cal.step=0; cal.retry_ns=0; }
    g.state=G_IDLE; g.lost=0; g.moved=0; g.strips=g.loaded=0; g.drawn=(struct desk_box){0,0,0,0};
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
}
int desk_anim3d_prepare(struct desktop *d, struct desk_box hold, struct desk_box image, int kind)
{
    if (g.d && g.d!=d) desk_anim3d_end(g.d);
    desk_anim3d_end(d);
    g.d=d; g.reason=DESK_GPU_OFF;
    if (kind!=DESK_ANIM_CLOSE && kind!=DESK_ANIM_MINIMISE) return 0;
    if (!d->time_ns || hold.w<=0 || hold.h<=0) return 0;
    uint64_t px=(uint64_t)hold.w*(uint64_t)hold.h;
    if (px<=desk_sprite_budget_px(d)) return 0;   /* the CPU path draws its whole motion */
    if (disabled) { g.reason=DESK_GPU_DISABLED; return 0; }
    const struct desk_gpu_backend *b=backend();
    if (!b || !b->query || !b->open || !b->image || !b->load || !b->probe || !b->draw || !b->present || !b->close || !b->texture_need) {
        g.reason=DESK_GPU_UNAVAILABLE; return 0;
    }
    /* The 3D engine's copy would cover a software pointer (its save-under is RAM). */
    if (!d->hw_cursor) { g.reason=DESK_GPU_CURSOR; return 0; }
    if (d->saver_active || d->flip_front || d->flip_page || !d->accel) return 0;
    if (!cal.fill_ps) { g.reason=DESK_GPU_UNCALIBRATED; return 0; }
    uint32_t texture=0;
    int e=b->query(b->ctx,d->width,d->height,d->accel_generation,&texture);
    if (e) { g.reason=e==-EBUSY ? DESK_GPU_BUSY : e==-EACCES ? DESK_GPU_REFUSED : DESK_GPU_UNAVAILABLE; return 0; }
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
    /* The device now, before the caller chooses the hold: an OPEN the kernel
     * refuses (a client opened after the QUERY, the heap or the engine not
     * available now, the display no longer the desktop's) leaves this motion
     * to round 4's ring hold, whose off-screen rows the 3D heap would have
     * taken. A refusal, never a fault (lose). Its time is the click's turn,
     * before the first frame (the image waits at its start for its strips in
     * any case), and counts in the record's tex_upload_us (start). The OPEN
     * hands the 2D off-screen rows to the 3D heap (savage2d_cache_transfer,
     * a new cache epoch): the hold below keeps none, and the next frame's
     * vram_query learns the epoch before any engine copy. */
    g.b=b;
    uint64_t t0=clock_ns(d);
    e=b->open(b->ctx,d->width,d->height,d->accel_generation);
    g.open_ns=clock_ns(d)-t0;
    if (e) { g.reason=e==-EBUSY ? DESK_GPU_BUSY : e==-EACCES ? DESK_GPU_LEASE : DESK_GPU_REFUSED; return 0; }
    g.open=1; g.state=G_PENDING; g.lost=0; g.moved=0;
    g.began_ns=g.last_tick_ns=d->now_ns;
    return 1;
}
void desk_anim3d_start(struct desktop *d)
{
    d->animation.stats.gpu_reason=g.d==d ? g.reason : DESK_GPU_OFF;
    /* the rate the choice was made with (0: none measured) */
    d->animation.stats.gpu_rate_ps=g.d==d && (g.state!=G_IDLE || g.reason!=DESK_GPU_OFF) ? learned_ps : 0;
    if (g.d!=d || g.state!=G_PENDING) return;
    d->animation.stats.tex_upload_ns=g.open_ns;   /* the device's opening (prepare) */
    const struct desk_sprite *s=&d->animation.sprite;
    if (!d->animation.active || !s->img || s->slide || s->img_w<=0 || s->img_h<=0) { desk_anim3d_end(d); return; }
    /* The screen shows the window where the image starts (the motion's
     * full-size end: its frame's on-screen part). */
    g.drawn=d->animation.from;
}
uint64_t desk_anim3d_budget_px(const struct desktop *d)
{
    return g.d==d && g.state!=G_IDLE && !g.lost ? UINT64_MAX : 0;
}
int desk_anim3d_tick(struct desktop *d)
{
    if (g.d!=d) return 0;
    if (g.lost) {
        /* Lost before the image moved (busy, late, a fault while loading):
         * the motion goes on without an image, its hold staging the scene in
         * slices and committing it in one frame (the CPU paths' way for a
         * window above their budget); after it moved: the motion ends now. */
        int moved=g.moved;
        g.lost=0; desk_anim3d_end(d);
        return moved ? -1 : -2;
    }
    if (g.state==G_IDLE) return 0;
    if (!d->animation.active) { desk_anim3d_end(d); return 0; }
    /* The image waits at its start while its device opens and its strips
     * upload (a few a frame), and then while the scene behind it is still
     * being staged: once it moves, each refresh's work is the 3D frame and
     * the uncovered rows only, never a staging slice beside a full-size 3D
     * frame (that frame alone takes most of a refresh). The motion's clock
     * does not run (the record's span shows the wait, tex_upload_us the
     * device's work; the staging gate's own allowance, extend_ms, is
     * untouched). Loading beyond DESK_GPU_LOAD_NS: the change goes as on the
     * CPU path; staging beyond it: the motion starts and the gate stages. */
    int staging=g.state==G_RUNNING && d->animation.hold.active && desk_hold_pending(d) && !g.moved;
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
int desk_anim3d_owned(const struct desktop *d, struct desk_box *out)
{
    if (g.d!=d || g.state!=G_RUNNING || g.lost || !d->animation.active) return 0;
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
uint64_t desk_anim3d_rate_ps(const struct desktop *d) { (void)d; return rate_ps(); }
int desk_anim3d_carried(const struct desktop *d)
{
    if (!d->animation.active) return 0;
    return (g.d==d && g.state==G_RUNNING && !g.lost && g.moved) || d->animation.stats.gpu_reason==DESK_GPU_ON;
}
uint64_t desk_anim3d_reserve_ns(const struct desktop *d)
{
    if (g.d!=d || g.lost) return 0;
    return g.state==G_LOADING ? DESK_GPU_LOAD_RESERVE_NS : 0;
}
static void load_step(struct desktop *d)
{
    const struct desk_gpu_backend *b=g.b;
    uint64_t t0=clock_ns(d);
    int e=0;
    if (g.state==G_PENDING) {
        /* The device is open (prepare: the kernel reserved the 3D heap from
         * the desktop's 2D off-screen rows, not zero-filled for the desktop's
         * client, wrote its guard pages and started the verifier; Mesa's
         * context). The image the motion took becomes its strip grid. */
        const struct desk_sprite *s=&d->animation.sprite;
        int n=b->image(b->ctx,s->img,(uint32_t)s->img_w,(uint32_t)s->img_w,(uint32_t)s->img_h);
        if (n<=0) {
            e=n<0 ? n : -EINVAL;
            if (e==-ENOSPC) { set_reason(d,DESK_GPU_MEMORY); close_device(); g.lost=1; return; }
        } else { g.strips=(unsigned)n; g.loaded=0; g.state=G_LOADING; }
        /* No strip in this frame: the change's first frame carries its own
         * work (a minimise's taskbar, the first staging slice). */
    } else {
        /* Strips while this frame's share lasts, at least one (each is one
         * 512x64 texture, 128 KiB: Mesa's texstore and tiling, and one
         * kernel transfer into the card heap). */
        do {
            e=b->load(b->ctx,g.loaded);
            if (!e) g.loaded++;
        } while (!e && g.loaded<g.strips && clock_ns(d)-t0<DESK_GPU_LOAD_SLICE_NS);
        if (!e && g.loaded==g.strips) g.state=G_RUNNING;
    }
    d->animation.stats.tex_upload_ns+=clock_ns(d)-t0;
    if (e) lose(d,e);
}
void desk_anim3d_frame(struct desktop *d)
{
    if (g.d!=d || g.state==G_IDLE || g.lost) return;
    if (!d->animation.active || !d->animation.sprite.img) { desk_anim3d_end(d); return; }
    if (g.state!=G_RUNNING) { load_step(d); return; }
    struct desk_box q;
    if (!desk_anim3d_owned(d,&q)) {
        /* The image fades (the CPU blends it): it never becomes opaque
         * again in a close or minimise, so the device goes back now and the
         * 2D engine gets its off-screen rows again. */
        if (g.drawn.w>0 || g.reason==DESK_GPU_ON) desk_anim3d_end(d);
        return;
    }
    if (q.x==g.drawn.x && q.y==g.drawn.y && q.w==g.drawn.w && q.h==g.drawn.h) return;   /* on the screen already */
    uint64_t t0=clock_ns(d);
    const struct desk_gpu_backend *b=g.b;
    int e=b->draw(b->ctx,q.x,q.y,q.w,q.h);
    if (!e) e=b->present(b->ctx,q.x,q.y,q.x+q.w,q.y+q.h);
    uint64_t spent=clock_ns(d)-t0, px=(uint64_t)q.w*(uint64_t)q.h;
    if (e) {
        /* What the 3D engine did not show is the CPU's: composed (the image
         * by the CPU path now) and presented in this frame. */
        g.drawn=(struct desk_box){0,0,0,0};
        lose(d,e);
        desk_present_now(d,q);
        return;
    }
    g.drawn=q;
    set_reason(d,DESK_GPU_ON);
    __typeof__(d->animation.stats) *a=&d->animation.stats;
    a->gpu_frames++;
    if (spent>a->gpu_ns_max) a->gpu_ns_max=spent;
    if (px>a->gpu_px_max) a->gpu_px_max=px;
    if (px>=65536u && d->time_ns) {
        /* a pixel's part: the frame's fixed part (its requests, Mesa's
         * submission) is DESK_GPU_FRAME_NS apart */
        uint64_t sample=(spent>DESK_GPU_FRAME_NS ? spent-DESK_GPU_FRAME_NS : 0)*1000ull/px;
        learned_ps=learned_ps ? (learned_ps*3u+sample)/4u : sample;
    }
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
    char line[256];
    uint64_t px=(uint64_t)cal.box.w*(uint64_t)cal.box.h;
    int n=snprintf(line,sizeof(line),"[desktop] anim3d calibrate box=%dx%d px=%llu open_us=%llu probe_us=%llu fill_ps=%llu "
        "rate_ps=%llu result=%s error=%d\n",cal.box.w,cal.box.h,(unsigned long long)px,(unsigned long long)(cal.open_ns/1000u),
        (unsigned long long)(probe_ns/1000u),(unsigned long long)cal.fill_ps,(unsigned long long)learned_ps,result,error);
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
    if (cal.fill_ps || disabled || cal.failures>=DESK_GPU_CAL_TRIES) return 0;
    if (g.d && g.state!=G_IDLE) return 0;   /* a motion has the 3D path */
    const struct desk_gpu_backend *b=backend();
    if (!b || !b->query || !b->open || !b->image || !b->load || !b->probe || !b->close || !b->texture_need) return 0;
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
        int e=b->query(b->ctx,d->width,d->height,d->accel_generation,&texture);
        if (!e && b->texture_need(probe_w(box.w),probe_h(box.h))>texture) e=-ENOSPC;
        if (e) { cal.retry_ns=now+DESK_GPU_CAL_RETRY_NS; return 0; }
        if (g.d && g.d!=d) desk_anim3d_end(g.d);
        g.d=d; g.b=b; g.state=G_IDLE; g.lost=0;
        cal.box=box;
        e=b->open(b->ctx,d->width,d->height,d->accel_generation);
        cal.open_ns=clock_ns(d)-t0;
        if (e) {
            /* never a fault: the kernel's OPEN refusal (as a motion's) */
            cal.failures++; cal.retry_ns=now+DESK_GPU_CAL_RETRY_NS;
            cal_record("open-refused",e,0);
            return 1;
        }
        g.open=1; cal.step=1;
        return 1;
    }
    if (cal.step==1) {
        /* One strip of the window as the screen shows it (the RAM frame). */
        const uint32_t *pixels=d->pixels+(size_t)cal.box.y*d->width+(size_t)cal.box.x;
        int n=b->image(b->ctx,pixels,d->width,probe_w(cal.box.w),probe_h(cal.box.h));
        int e=n<=0 ? (n<0 ? n : -EINVAL) : b->load(b->ctx,0);
        if (e) return cal_fail(e);
        cal.step=2;
        return 1;
    }
    int e=b->probe(b->ctx,cal.box.x,cal.box.y,cal.box.w,cal.box.h);
    uint64_t spent=clock_ns(d)-t0, px=(uint64_t)cal.box.w*(uint64_t)cal.box.h;
    if (e) return cal_fail(e);
    close_device();
    cal.step=0;
    uint64_t fill=(spent>DESK_GPU_PROBE_FIXED_NS ? spent-DESK_GPU_PROBE_FIXED_NS : 0)*1000ull/px;
    cal.fill_ps=fill ? fill : 1u;
    learned_ps=cal.fill_ps+DESK_GPU_COPY_PS;
    cal_record("ok",0,spent);
    return 2;
}
