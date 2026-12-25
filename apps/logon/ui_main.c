/* SPDX-License-Identifier: MIT
 * Sealed SYSTEM LOGON_UI image (/System/Services/logon-ui). PID 1 installs
 * its private console and the trusted display/input pair before publication
 * and names them in CIUKI_DISPLAY_FD/CIUKI_INPUT_FD (sec-k07); it registers
 * no service and owns no authority. It paints only while the trusted domain
 * owns the console: a present answers EBUSY otherwise (or while PID 1's
 * neutral frame is still owed) and is retried. Input reads come only from
 * the trusted domain; RESYNC or ATTENTION after a domain switch wakes it.
 */
#include "ui.h"
#include "frame.h"
#include "motion.h"
#include "../desktop/pointer_position.h"
#include "../desktop/precise_clock.h"
#include "sys_ciuki.h"
#include "../desktop/theme.h"
#include "../libdeskui/keymap.h"
#include "keyboard.h"
#include <ciuki/surface.h>
#ifdef __i386__
#include <ciuki/timezone.h>
#endif
#include <ciuki/channel.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define CALL_TIMEOUT_MS 30000u
#define LUI_PREFS_MS 2000u   /* fx-logonframe: desk_theme_poll's re-read period */

static struct lui ui;
static struct lgn_client logon_link, auth_link;
static struct lui_frame frame;
static struct desktop screen;
static uint32_t portrait_pixels[256 * 256];
static struct { int display, input, surface; unsigned width, height; size_t mapped; uint32_t *pixels; } N;

static uint64_t now_ms(void *ctx) { (void)ctx; return lgn_client_ciuki.now_ms(NULL); }
static int call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap,
                size_t *used, int *status)
{
    (void)ctx;
    struct lgn_client *c=service==LGN_SERVICE_AUTH ? &auth_link : &logon_link;
    int e=0;
    for (unsigned attempt=0;attempt<2;attempt++) {   /* one reconnect after a LOGON/ACCOUNT restart */
        e=lgn_client_call(c,op,0,body,n,reply,cap,used,status,CALL_TIMEOUT_MS);
        if (!e || (e!=-ESRCH && e!=-EPIPE)) break;
    }
    return e;
}
/* fx-logonframe: LOGON_UI's asynchronous LOGON requests (the state poll and
 * the automatic follow-ups, ui.h) in two halves on the LOGON link. Neither
 * half waits on the paint loop's behalf (wait 0): a request the kernel
 * refuses for backpressure is posted again on a later tick (round 2). A link
 * LOGON closed (a LOGON restart) is reconnected and the request sent again
 * once, as call does; that resend is posted too. */
static struct { uint32_t op; size_t bytes; uint8_t body[64]; unsigned resent; int unsent; } async_request;
static int async_post(int wait)
{
    int e=0;
    for (unsigned attempt=0;attempt<2;attempt++) {   /* one reconnect after a LOGON restart */
        e=wait ? lgn_client_send(&logon_link,async_request.op,0,async_request.body,async_request.bytes,CALL_TIMEOUT_MS)
               : lgn_client_post(&logon_link,async_request.op,0,async_request.body,async_request.bytes,CALL_TIMEOUT_MS);
        if (!e || (e!=-ESRCH && e!=-EPIPE)) break;
    }
    async_request.unsent=e==-EAGAIN;
    return e;
}
static int async_send(void *ctx, uint32_t op, const void *body, size_t n)
{
    (void)ctx;
    if (n>sizeof(async_request.body) || (n && !body)) return -EINVAL;
    async_request.op=op; async_request.bytes=n; async_request.resent=0;
    if (n) memcpy(async_request.body,body,n);
    int e=async_post(0);
    async_request.unsent=0;   /* -EAGAIN: lui keeps the request and sends it again */
    return e;
}
static int async_collect(void *ctx, void *reply, size_t cap, size_t *used, int *status, int wait)
{
    (void)ctx;
    for (;;) {
        if (async_request.unsent) {   /* the reconnect's resend met backpressure */
            int e=async_post(wait);
            if (e) { *used=0; *status=0; return e; }
        }
        int e=lgn_client_receive(&logon_link,reply,cap,used,status,wait);
        if ((e!=-ESRCH && e!=-EPIPE) || async_request.resent) return e;
        async_request.resent=1;
        e=async_post(wait);
        if (e==-EAGAIN && !wait) return e;   /* unsent: posted again on the next collect */
        if (e) return e;
    }
}
static void log_line(void *ctx, const char *line) { (void)ctx; lgn_log_ciuki(line); }
/* Use the desktop's bounded, continuously calibrated clock too: the trial
 * Pentium III-M can change its TSC rate with SpeedStep. A calibration frozen
 * four seconds after boot is not a clock for later animation measurements. */
static struct desk_precise_clock clock_us;
static uint64_t cycles(void)
{
#if defined(__i386__) || defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#else
    return 0;
#endif
}
static uint64_t now_us(void *ctx)
{
    (void)ctx;
    uint64_t ns=now_ms(NULL)*1000000ull;
    return desk_precise_now(&clock_us,ns,cycles())/1000ull;
}
/* fx-logonui: the top bar clock. Local wall time is UTC (time) plus the
 * system zone's current offset, the desktop tray's rule (desktop.c
 * desktop_time_refresh); the offset is re-read once a minute. */
static int64_t wall_s(void *ctx)
{
    (void)ctx;
    time_t utc=time(NULL);
    if (utc<0) return -1;
#ifdef __i386__
    static int64_t offset; static uint64_t next;
    uint64_t ms=now_ms(NULL);
    if (!next || ms>=next) {
        struct ciuki_time_zone z; memset(&z,0,sizeof(z));
        if (!ciuki_time_zone(&z,CIUKI_TIME_GET)) offset=(int64_t)z.offset_minutes*60;
        next=ms+60000;
    }
    return (int64_t)utc+offset;
#else
    return (int64_t)utc;
#endif
}
static const struct lui_host host={NULL,now_ms,call,log_line,now_us,async_send,async_collect};

static int descriptor(const char *name)
{
    const char *v=getenv(name);
    if (!v || !*v) return -1;
    char *end; long n=strtol(v,&end,10);
    return *end || n<3 || n>=64 ? -1 : (int)n;
}
static void surface_close(void)
{
    desk_render_release(&screen);
    if (N.pixels) munmap(N.pixels,N.mapped);
    if (N.surface>=0) close(N.surface);
    N.pixels=NULL; N.surface=-1;
}
/* The framebuffer may change size while a session owns it (display modes). */
static int surface_open(void)
{
    struct ciuki_framebuffer_info fb={.size=sizeof(fb)};
    if (ciuki_display_info(N.display,&fb)) return -errno;
    if (fb.width<LUI_W || fb.height<LUI_H || fb.width>2048 || fb.height>2048) return -ENOTSUP;
    if (N.pixels && fb.width==N.width && fb.height==N.height) return 0;
    surface_close();
    N.surface=ciuki_surface_create(fb.width,fb.height,CIUKI_SURFACE_XRGB8888);
    if (N.surface<0) return -errno;
    N.mapped=((size_t)fb.width*fb.height*4+4095)&~(size_t)4095;
    void *p=ciuki_surface_map(N.surface,PROT_READ|PROT_WRITE);
    if (p==MAP_FAILED) { int e=-errno; surface_close(); return e; }
    N.pixels=p; N.width=fb.width; N.height=fb.height;
    screen.width=fb.width; screen.height=fb.height;
    screen.pixels=p; screen.output=N.surface;
    screen.lfb_bytes_per_pixel=(fb.bpp+7)/8;
    du_screen_invalidate(&screen);
    desk_accel_reset(&screen,fb.generation);
    /* fx-logon-latency: a new mode rebuilds the sampling tables.
     * fx-animfluid: not the static layer: it is design-sized and keyed by
     * theme, appearance, scale and portrait (layer_current), none of which a
     * mode changes. Invalidating it here threw away the layer main() builds
     * before the first frame (T23 boot 48: builds=2, static_us=1073000 on
     * the first logon frame). */
    lui_frame_invalidate(&frame);
    return 0;
}
static uint64_t monotonic_ns(void) { return now_ms(NULL)*1000000ull; }
/* fx-logon-latency: one "[logon-ui] frame" record per view change, per
 * first frame after start or a domain switch, with the cost of every stage
 * since the trigger (retries included), plus the cost of the hover/typing
 * frames presented while the previous view was shown. */
static struct {
    const char *reason;
    uint64_t start_us, redraw_us, step_us;
    uint32_t mode; int view, logged;
    unsigned attempts, inputs;
    uint64_t input_max_us, input_sum_us;
    struct lui_cost cost;
    struct lui_frame_stats fs;
} rec;
static void drop(void)
{
    struct lui_cost c; struct lui_frame_stats f;
    lui_cost_take(&ui,&c); lui_frame_stats_take(&frame,&f);
    memset(&rec.cost,0,sizeof(rec.cost)); memset(&rec.fs,0,sizeof(rec.fs));
    rec.redraw_us=0; rec.attempts=0;
}
static void arm(const char *reason)
{
    if (rec.reason) return;   /* the earliest trigger owns the wait and the costs */
    drop();                   /* not the idle polls before it */
    rec.reason=reason; rec.start_us=now_us(NULL);
}
static void collect(void)
{
    struct lui_cost c; struct lui_frame_stats f;
    lui_cost_take(&ui,&c); lui_frame_stats_take(&frame,&f);
    rec.cost.query_us+=c.query_us; rec.cost.list_us+=c.list_us; rec.cost.static_us+=c.static_us; rec.cost.view_us+=c.view_us;
    rec.cost.queries+=c.queries; rec.cost.lists+=c.lists; rec.cost.static_builds+=c.static_builds;
    rec.fs.diff_us+=f.diff_us; rec.fs.compose_us+=f.compose_us; rec.fs.composed_px+=f.composed_px;
    rec.fs.damage_px+=f.damage_px; rec.fs.binds+=f.binds; rec.fs.full+=f.full; rec.fs.damage_boxes+=f.damage_boxes;
}
static unsigned clip_us(uint64_t v) { return v>4000000000ull ? 4000000000u : (unsigned)v; }
static void frame_record(void)
{
    collect();
    uint32_t mode=ui.state_valid ? ui.state.mode : 0;
    int changed=!rec.logged || mode!=rec.mode || ui.view!=rec.view;
    uint64_t render=rec.cost.static_us+rec.cost.view_us+rec.fs.diff_us+rec.redraw_us;
    if (!rec.reason && !changed) {
        /* An input frame: hover, typing, focus or status on the same view. */
        rec.inputs++; rec.input_sum_us+=render;
        if (render>rec.input_max_us) rec.input_max_us=render;
    } else {
        char line[232];
        uint64_t end=now_us(NULL), start=rec.reason ? rec.start_us : rec.step_us;
        uint64_t compose=rec.fs.compose_us, redraw=rec.redraw_us, present=redraw>compose ? redraw-compose : 0;
        snprintf(line,sizeof(line),"[logon-ui] frame mode=%s view=%s reason=%s wait_ms=%u query_us=%u list_us=%u "
                 "static_us=%u view_us=%u diff_us=%u compose_us=%u present_us=%u total_us=%u",
                 lui_mode_name(mode),lui_view_name(ui.view),rec.reason ? rec.reason : "view",
                 clip_us((end-start)/1000),clip_us(rec.cost.query_us),clip_us(rec.cost.list_us),clip_us(rec.cost.static_us),
                 clip_us(rec.cost.view_us),clip_us(rec.fs.diff_us),clip_us(compose),clip_us(present),
                 clip_us(render+rec.cost.query_us+rec.cost.list_us));
        lgn_log_ciuki(line);
        snprintf(line,sizeof(line),"[logon-ui] frame-detail queries=%u lists=%u builds=%u attempts=%u binds=%u full=%u "
                 "damage=%u damage_px=%u composed_px=%u screen=%ux%u inputs=%u input_max_us=%u input_avg_us=%u mhz=%u",
                 rec.cost.queries,rec.cost.lists,rec.cost.static_builds,rec.attempts,rec.fs.binds,rec.fs.full,
                 rec.fs.damage_boxes,clip_us(rec.fs.damage_px),clip_us(rec.fs.composed_px),screen.width,screen.height,
                 rec.inputs,clip_us(rec.input_max_us),rec.inputs ? clip_us(rec.input_sum_us/rec.inputs) : 0u,
                 clock_us.scale ? (unsigned)((1000ull<<32)/clock_us.scale) : 0u);
        lgn_log_ciuki(line);
        rec.mode=mode; rec.view=ui.view; rec.logged=1;
        rec.inputs=0; rec.input_sum_us=rec.input_max_us=0;
    }
    rec.reason=NULL; rec.attempts=0; rec.redraw_us=0;
    memset(&rec.cost,0,sizeof(rec.cost)); memset(&rec.fs,0,sizeof(rec.fs));
}
/* fx-animfluid: one "[logon] transition" record per screen-change dissolve
 * (motion.h): what changed, the frames presented, the largest interval
 * between two frames (the first counted from the trigger), the largest
 * per-frame cost and damage. The area self-test reads these (logon kind). */
static struct {
    uint32_t key; int key_valid, show, open, kind;
    unsigned started;
    uint64_t first_us;   /* trigger to the first frame of the change on the screen */
    uint64_t phase_us;   /* the first completed frame: subsequent display periods */
    uint64_t cost_hint_us; /* recent dissolve cost; first full-screen frame is different */
    uint32_t target;     /* screen_key() of the open change */
    char shown[32], from[32], to[32];   /* shown: the last presented screen */
    struct lui_motion_stats st;
} motion;
/* The view's microsecond clock (the TSC clock natively, a scripted one in
 * the host tests); 0 without one, and then nothing dissolves. */
static uint64_t motion_us(void) { return ui.host && ui.host->now_us ? ui.host->now_us(ui.host->ctx) : 0; }
static uint32_t screen_key(void)
{
    uint32_t mode=ui.state_valid ? ui.state.mode : 0;
    return (mode&0xffu)|((uint32_t)(ui.view&0xff)<<8)|((uint32_t)(ui.se.action&0xff)<<16);
}
static void screen_name(char *out, size_t n)
{ snprintf(out,n,"%s/%s",lui_mode_name(ui.state_valid ? ui.state.mode : 0),lui_view_name(ui.view)); }
static void motion_record(int interrupted)
{
    if (!motion.open) return;
    motion.open=0;
    char line[232];
    uint64_t ms=(motion.st.end_us>motion.st.start_us ? motion.st.end_us-motion.st.start_us : 0)/1000;
    snprintf(line,sizeof(line),"[logon] transition kind=%s from=%s to=%s frames=%u ms=%u frame_max_us=%u cost_max_us=%u "
             "damage_px_max=%u first_us=%u interrupted=%d screen=%ux%u",
             motion.kind==LUI_MOTION_SHOW ? "show" : "screen",motion.from,motion.to,motion.st.frames,clip_us(ms),
             motion.st.frame_max_us,motion.st.cost_max_us,motion.st.damage_px_max,clip_us(motion.first_us),interrupted,
             screen.width,screen.height);
    lgn_log_ciuki(line);
}
/* Before a full repaint: dissolve when the screen changed (or the console
 * just came back), unless it continues the desktop's session-end card
 * (ENDING/POWER after a domain switch show the same card). */
static void motion_request(void)
{
    uint32_t key=screen_key(), mode=ui.state_valid ? ui.state.mode : 0;
    int kind=LUI_MOTION_NONE;
    if (motion.show) {
        motion.show=0;
        if (mode!=LGN_MODE_ENDING && mode!=LGN_MODE_POWER && mode!=LGN_MODE_HIDDEN) kind=LUI_MOTION_SHOW;
    } else if (motion.key_valid && key!=motion.key) kind=LUI_MOTION_SCREEN;
    int direction=ui.motion_dir ? ui.motion_dir : 1;
    ui.motion_dir=0;
    if (!kind) return;
    /* fx-vmshake: the same change, still without a frame on the screen (a
     * refused present: the display stops at Shut Down), continues; only a
     * new screen interrupts it. VMware logged the restart 50 times a second
     * for 10 minutes after a refused power off. */
    if (motion.open && key==motion.target && kind==motion.kind) return;
    if (motion.open) motion_record(1);   /* a new screen restarts the dissolve from the shown image */
    snprintf(motion.from,sizeof(motion.from),"%s",kind==LUI_MOTION_SHOW ? "console" : motion.shown);
    screen_name(motion.to,sizeof(motion.to));
    motion.kind=kind; motion.target=key; motion.started=frame.tr_started; motion.first_us=0;
    lui_motion_begin(&motion.st,motion_us());
    motion.open=1;
    lui_frame_transition(&frame,kind,direction);
}
/* After a successful present: count the frame; close the record when the
 * dissolve landed (or never started: nothing differed). */
static void motion_presented(uint64_t cost_us, uint64_t damage_px)
{
    motion.key=screen_key(); motion.key_valid=1;
    screen_name(motion.shown,sizeof(motion.shown));
    /* fx-animfluid round 3: the frame is on the screen; a SHOW's dissolve
     * clock starts now, and the next frame advances from this one. */
    lui_frame_presented(&frame,motion_us());
    if (!motion.open) return;
    if (frame.tr_started==motion.started) { motion.open=0; return; }   /* no dissolve: immediate change */
    uint64_t now=motion_us();
    if (!motion.first_us) {
        /* The first frame of the change is on the screen (a SHOW: the bare
         * card over the whole screen; a SCREEN: the first dissolve step,
         * built with the new screen's layout): first_us is the response to
         * the trigger, and the dissolve's frames are timed from here. */
        motion.first_us=now>motion.st.start_us ? now-motion.st.start_us : 1;
        motion.phase_us=now;
        motion.cost_hint_us=cost_us<LUI_MOTION_FRAME_US/2u ? cost_us : LUI_MOTION_FRAME_US/2u;
        lui_motion_begin(&motion.st,now);
        motion.st.frames=1;   /* frames counts every frame; frame_max_us the intervals after the first */
    }
    else {
        lui_motion_frame(&motion.st,now,cost_us,damage_px);
        if (cost_us>motion.cost_hint_us && cost_us<LUI_MOTION_FRAME_US) motion.cost_hint_us=cost_us;
    }
    if (!lui_frame_animating(&frame)) motion_record(0);
}
static int present(void)
{
    rec.attempts++;
    if (surface_open()) return -EAGAIN;
    int e=desk_pointer_sync(&screen);
    if (e) return e;
    lui_frame_pointer(&screen,&ui);
    if (ui.dirty || !screen.frame_valid || lui_frame_animating(&frame)) lui_frame_bind(&screen,&frame,&ui);
    screen.now_ns=monotonic_ns();
    errno=0;
    uint64_t begin=now_us(NULL);
    int r=desk_redraw(&screen);
    rec.redraw_us+=now_us(NULL)-begin;
    /* Accelerator callbacks return negative errors directly; the shared
     * compositor can return -1 without changing errno during recovery. */
    if (r<0) return errno ? -errno : r<-1 ? r : -EIO;
    /* A busy/fenced pointer transition is an incomplete frame even if no
     * syscall failed. Do not enable the trusted controls until it commits. */
    if (!screen.frame_valid || !screen.scanout_valid || screen.damage.count || screen.present_damage.count ||
        screen.cursor_dirty || screen.recovering_fence) return -EAGAIN;
    static int reported=-1;
    int state=screen.hw_cursor ? (screen.hw_colour_cursor ? 2 : 1) : 0;
    if (state!=reported) {
        char line[128];
        snprintf(line,sizeof(line),"[logon-ui] renderer=desktop pointer=%s generation=%u",state==2 ? "argb" : state ? "hw" : "sw",screen.accel_generation);
        lgn_log_ciuki(line); reported=state;
    }
    return 0;
}
static void load_portrait(const uint32_t **out)
{
    FILE *f=fopen("/system/assets/ciuki-portrait.xrgb","rb");
    *out=NULL;
    if (!f) return;
    if (fread(portrait_pixels,1,sizeof(portrait_pixels),f)==sizeof(portrait_pixels)) *out=portrait_pixels;
    fclose(f);
}
/* The saved machine default, rather than a previous session's active locale. */
static int machine_layout(void)
{
    FILE *f=fopen("/system/settings/desktop.cfg","r");
    if (!f) return DU_LAYOUT_US;
    char line[128]; struct logon_keyboard keyboard={DU_LAYOUT_US,-1};
    while (fgets(line,sizeof(line),f)) {
        logon_keyboard_line(&keyboard,line);
    }
    fclose(f);
    return logon_keyboard_layout(&keyboard);
}
/* The secure desktop has no application channel. Until a user session owns
 * it, its preference is the same saved machine default as its keyboard. */
static unsigned machine_blink(void)
{
    FILE *f=fopen(DESK_SETTINGS_PATH,"r");unsigned blink=530;if(!f)return blink;
    char line[128];
    while(fgets(line,sizeof(line),f))if(!strncmp(line,"cursor_blink_ms=",16)) {
        char *end;unsigned long n=strtoul(line+16,&end,10);
        while(*end==' ' || *end=='\r' || *end=='\n')end++;
        if(end!=line+16 && !*end && n<=1200)blink=(unsigned)n;
    }
    fclose(f);return blink;
}
static void sleep_ms(unsigned ms)
{ struct timespec t={.tv_sec=(time_t)(ms/1000u),.tv_nsec=(long)(ms%1000u)*1000000L}; nanosleep(&t,NULL); }

/* One native input/query/presentation iteration; also exercised by host
 * regressions with the real view and compositor. */
static int step(const struct ciuki_input_event *events,int n,int owed)
{
    rec.step_us=now_us(NULL);
    if (!rec.reason) drop();   /* an unarmed record covers this step only */
    for (int i=0;i<n;i++) {
        struct ciuki_input_event e=events[i];
        if (e.type==CIUKI_INPUT_RESYNC || e.type==CIUKI_INPUT_ATTENTION) {
            arm(e.type==CIUKI_INPUT_RESYNC ? "resync" : "attention");
            motion.show=1;   /* fx-animfluid: the console was elsewhere */
            du_screen_resync(&screen);
            /* A hidden session can change modes. Restore/apply motion only
             * after surface_open has refreshed the physical clamp bounds. */
            if (!surface_open()) (void)desk_pointer_sync(&screen);
            owed=1;
        }
        if (e.type==CIUKI_INPUT_MOTION) {
            if (screen.pointer_resync && (surface_open() || desk_pointer_sync(&screen))) continue;
            int64_t x=(int64_t)screen.mouse_x+e.value, y=(int64_t)screen.mouse_y+e.value2;
            screen.mouse_x=x<0 ? 0 : x>=screen.width ? (int)screen.width-1 : (int)x;
            screen.mouse_y=y<0 ? 0 : y>=screen.height ? (int)screen.height-1 : (int)y;
            desk_cursor_motion(&screen);
            lui_frame_pointer(&screen,&ui);
            e.value=ui.mouse_x; e.value2=ui.mouse_y;
        }
        lui_input(&ui,&e);
    }
    int was_visible=ui.visible;
    /* fx-logonframe: the saved preferences (caret blink, theme) are file
     * reads; they wait while a dissolve or the marquee runs, and the blink
     * is re-read on the theme's two-second cadence (was every state poll,
     * 50 ms on a progress screen). */
    int moving=lui_frame_animating(&frame) || lui_animating(&ui);
    static uint64_t blink_next;
    if(ui.visible && !moving && now_ms(NULL)>=blink_next) {
        blink_next=now_ms(NULL)+LUI_PREFS_MS;
        unsigned blink=machine_blink();
        if(blink!=ui.caret_blink_ms) {ui.caret_blink_ms=blink;ui.caret_next=0;ui.caret_on=1;ui.dirty=1;}
    }
    lui_tick(&ui);
    if (ui.visible && !moving && desk_theme_poll(DESK_SETTINGS_PATH,monotonic_ns())) {
        /* fx-logon-latency: a theme change rebuilds the cached layer. */
        lui_static_invalidate(); lui_frame_invalidate(&frame); ui.dirty=1;
    }
    /* RESYNC already restored the hotspot before this batch's motion.
     * Rebuild the frame without requesting that old position a second time. */
    if (ui.visible && !was_visible) { du_screen_invalidate(&screen); owed=1; arm("show"); motion.show=1; }
    if (!ui.visible && motion.open) { lui_frame_transition_cancel(&frame); motion_record(1); }
    int animating=lui_frame_animating(&frame);
    if (ui.visible && (ui.dirty || owed || animating || screen.cursor_dirty || screen.pointer_next)) {
        int view_change=ui.dirty || owed;
        if (ui.dirty==1 || owed) motion_request();
        uint64_t begin=motion_us(), damage=frame.stats.damage_px;
        int e=present();
        uint64_t cost=motion_us()-begin;
        lui_presented(&ui,e);
        owed=e!=0;
        if (!e) motion_presented(cost,frame.stats.damage_px>=damage ? frame.stats.damage_px-damage : 0);
        if (!e && view_change) frame_record();
        else if (!e && !rec.reason) drop();   /* pointer-only frame */
    }
    return owed;
}
/* A dissolve follows the first presentation's 60 Hz phase, allowing for
 * render cost. A marquee without a dissolve keeps the loop-start cadence;
 * idle input is read every 8 ms (half a frame). */
static unsigned pause_ms(int owed, uint64_t step_began_us)
{
    if (!ui.visible) return now_ms(NULL)<ui.settle_until ? 10u : 20u;
    if (lui_frame_animating(&frame) || lui_animating(&ui)) {
        uint64_t now=motion_us(), next=step_began_us+LUI_MOTION_FRAME_US;
        /* Pace presentation, accounting for the measured render cost. A
         * fixed delay from each loop's start adds cost changes and millisecond
         * sleep rounding to the interval between completed frames. */
        if (motion.open && motion.st.frames && motion.phase_us) {
            next=motion.phase_us+(uint64_t)motion.st.frames*LUI_MOTION_FRAME_US;
            uint64_t cost=motion.cost_hint_us;
            if (cost<LUI_MOTION_FRAME_US && next>cost) next-=cost;
        }
        if (now+1000u>=next) return 1u;
        return (unsigned)((next-now)/1000u);
    }
    return owed ? 10u : 8u;
}

#ifndef LUI_ACCOUNT_PICTURE_SOURCE
#define LUI_ACCOUNT_PICTURE_SOURCE du_account_picture
#endif
int main(void)
{
    /* fx-upd12xfails round 2: the kernel posts SIGPIPE before EPIPE to a sender
     * whose peer has gone (src/kernel/proc/channel.c, sockets.c), and its default
     * action ends the process. A service treats a vanished client as an error
     * of that exchange, as wineserver and Dropbear do (signal(SIGPIPE,SIG_IGN)
     * first in main / commonsetup): ignored before anything else runs. */
    if (signal(SIGPIPE,SIG_IGN)==SIG_ERR) lgn_log_ciuki("[logon-ui] start-failed stage=sigpipe");
    memset(&N,0,sizeof(N)); N.surface=-1;
    N.display=descriptor("CIUKI_DISPLAY_FD"); N.input=descriptor("CIUKI_INPUT_FD");
    if (N.display<0 || N.input<0 || N.display==N.input) {
        lgn_log_ciuki("[logon-ui] trusted display/input descriptors missing; idle");
        for (;;) sleep_ms(60000);
    }
    int flags=fcntl(N.input,F_GETFL);
    if (flags>=0) (void)fcntl(N.input,F_SETFL,flags|O_NONBLOCK);
    (void)now_us(NULL);   /* fx-logon-latency: start the TSC calibration */
    arm("start");
    const uint32_t *portrait;
    load_portrait(&portrait);
    lgn_client_init(&logon_link,&lgn_client_ciuki,LGN_SERVICE_LOGON,LGN_ROLE_LOGON);
    lgn_client_init(&auth_link,&lgn_client_ciuki,LGN_SERVICE_AUTH,LGN_ROLE_ACCOUNT);
    lui_account_picture=LUI_ACCOUNT_PICTURE_SOURCE;   /* fx-acctpics */
    lui_init(&ui,&host,portrait,machine_layout());ui.caret_blink_ms=machine_blink();lui_set_clock(&ui,wall_s);
    (void)desk_theme_poll(DESK_SETTINGS_PATH,monotonic_ns());
    du_screen_init(&screen,LUI_W,LUI_H);
    screen.display=N.display; screen.input=N.input;
    screen.ops.present=ciuki_present;
    screen.time_ns=monotonic_ns;
    screen.accel=ciuki_display_accel; screen.accel_info=ciuki_display_accel_info;
    screen.engine_info=ciuki_display_engine_info;
    screen.commands=ciuki_display_commands; screen.batch=ciuki_display_batch; screen.fence=ciuki_display_fence;
    screen.display_info=ciuki_display_info;
    screen.pointer_position=desk_native_pointer_position;
    /* fx-logon-latency: LOGON_UI is resident; build the static layer now so
     * the first trusted frame only copies it (Winlogon keeps its desktop). */
    {
        struct du_canvas c={frame.design,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
        desk_theme_logical(1); lui_paint(&ui,&c); desk_theme_logical(0);
    }
    lgn_log_ciuki("[logon-ui] trusted logon screen starting");
    int owed=1;
    motion.show=1;   /* fx-animfluid: the first screen dissolves in over the bare card */
    for (;;) {
        struct ciuki_input_event events[32];
        uint64_t began=motion_us();
        int n=ciuki_input_read(N.input,events,32);
        owed=step(events,n,owed);
        /* fx-logon-latency: a hidden UI looks for the RESYNC of a domain
         * switch every 20 ms (was 100 ms), every 10 ms while one settles. */
        sleep_ms(pause_ms(owed,began));
    }
}
