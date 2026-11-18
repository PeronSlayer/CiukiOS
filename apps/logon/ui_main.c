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
#include "../desktop/pointer_position.h"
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define CALL_TIMEOUT_MS 30000u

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
static void log_line(void *ctx, const char *line) { (void)ctx; lgn_log_ciuki(line); }
/* fx-logon-latency: microseconds from the TSC, calibrated against the 1 ms
 * monotonic clock over the first seconds of the process (the TSC rate is
 * fixed on the supported i686 baseline). Until 200 ms of calibration exist
 * the millisecond clock is used. The result never runs backwards. */
static struct { uint64_t tsc0, ms0, per_ms, last; int frozen; } clock_us;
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
    uint64_t ms=now_ms(NULL), tsc=cycles(), us;
    if (!clock_us.tsc0) { clock_us.tsc0=tsc; clock_us.ms0=ms; }
    if (!clock_us.frozen && ms-clock_us.ms0>=200 && tsc>clock_us.tsc0) {
        clock_us.per_ms=(tsc-clock_us.tsc0)/(ms-clock_us.ms0);
        if (ms-clock_us.ms0>=4000) clock_us.frozen=1;
    }
    us=clock_us.per_ms ? clock_us.ms0*1000+(tsc-clock_us.tsc0)*1000/clock_us.per_ms : ms*1000;
    if (us<clock_us.last) us=clock_us.last;
    return clock_us.last=us;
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
static const struct lui_host host={NULL,now_ms,call,log_line,now_us};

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
    /* fx-logon-latency: a new mode rebuilds the sampling tables and, by the
     * cache contract, the static layer. */
    lui_frame_invalidate(&frame); lui_static_invalidate();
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
                 (unsigned)(clock_us.per_ms/1000));
        lgn_log_ciuki(line);
        rec.mode=mode; rec.view=ui.view; rec.logged=1;
        rec.inputs=0; rec.input_sum_us=rec.input_max_us=0;
    }
    rec.reason=NULL; rec.attempts=0; rec.redraw_us=0;
    memset(&rec.cost,0,sizeof(rec.cost)); memset(&rec.fs,0,sizeof(rec.fs));
}
static int present(void)
{
    rec.attempts++;
    if (surface_open()) return -EAGAIN;
    int e=desk_pointer_sync(&screen);
    if (e) return e;
    lui_frame_pointer(&screen,&ui);
    if (ui.dirty || !screen.frame_valid) lui_frame_bind(&screen,&frame,&ui);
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
    if(ui.visible && now_ms(NULL)>=ui.next_query) {
        unsigned blink=machine_blink();
        if(blink!=ui.caret_blink_ms) {ui.caret_blink_ms=blink;ui.caret_next=0;ui.caret_on=1;ui.dirty=1;}
    }
    lui_tick(&ui);
    if (ui.visible && desk_theme_poll(DESK_SETTINGS_PATH,monotonic_ns())) {
        /* fx-logon-latency: a theme change rebuilds the cached layer. */
        lui_static_invalidate(); lui_frame_invalidate(&frame); ui.dirty=1;
    }
    /* RESYNC already restored the hotspot before this batch's motion.
     * Rebuild the frame without requesting that old position a second time. */
    if (ui.visible && !was_visible) { du_screen_invalidate(&screen); owed=1; arm("show"); }
    if (ui.visible && (ui.dirty || owed || screen.cursor_dirty || screen.pointer_next)) {
        int view_change=ui.dirty || owed;
        int e=present();
        lui_presented(&ui,e);
        owed=e!=0;
        if (!e && view_change) frame_record();
        else if (!e && !rec.reason) drop();   /* pointer-only frame */
    }
    return owed;
}

#ifndef LUI_ACCOUNT_PICTURE_SOURCE
#define LUI_ACCOUNT_PICTURE_SOURCE du_account_picture
#endif
int main(void)
{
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
    for (;;) {
        struct ciuki_input_event events[32];
        int n=ciuki_input_read(N.input,events,32);
        owed=step(events,n,owed);
        /* fx-logon-latency: a hidden UI looks for the RESYNC of a domain
         * switch every 20 ms (was 100 ms), every 10 ms while one settles. */
        sleep_ms(ui.visible ? (owed ? 10u : 20u) : now_ms(NULL)<ui.settle_until ? 10u : 20u);
    }
}
