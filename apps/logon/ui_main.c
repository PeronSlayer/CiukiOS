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
#include <ciuki/surface.h>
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
static const struct lui_host host={NULL,now_ms,call,log_line};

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
    return 0;
}
static uint64_t monotonic_ns(void) { return now_ms(NULL)*1000000ull; }
static int present(void)
{
    if (surface_open()) return -EAGAIN;
    int e=desk_pointer_sync(&screen);
    if (e) return e;
    lui_frame_pointer(&screen,&ui);
    if (ui.dirty || !screen.frame_valid) lui_frame_bind(&screen,&frame,&ui);
    screen.now_ns=monotonic_ns();
    errno=0;
    int r=desk_redraw(&screen);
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
/* The machine keyboard layout (desktop.cfg keyboard=us|it), US otherwise. */
static int machine_layout(void)
{
    FILE *f=fopen("/system/settings/desktop.cfg","r");
    if (!f) return DU_LAYOUT_US;
    char line[128]; int layout=DU_LAYOUT_US;
    while (fgets(line,sizeof(line),f)) {
        if (strncmp(line,"keyboard=",9)) continue;
        line[strcspn(line,"\r\n")]=0;
        int found=du_layout_find(line+9);
        if (found>=0) layout=found;
    }
    fclose(f);
    return layout;
}
static void sleep_ms(unsigned ms)
{ struct timespec t={.tv_sec=(time_t)(ms/1000u),.tv_nsec=(long)(ms%1000u)*1000000L}; nanosleep(&t,NULL); }

/* One native input/query/presentation iteration; also exercised by host
 * regressions with the real view and compositor. */
static int step(const struct ciuki_input_event *events,int n,int owed)
{
    for (int i=0;i<n;i++) {
        struct ciuki_input_event e=events[i];
        if (e.type==CIUKI_INPUT_RESYNC || e.type==CIUKI_INPUT_ATTENTION) {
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
    lui_tick(&ui);
    if (ui.visible && desk_theme_poll(DESK_SETTINGS_PATH,monotonic_ns())) ui.dirty=1;
    /* RESYNC already restored the hotspot before this batch's motion.
     * Rebuild the frame without requesting that old position a second time. */
    if (ui.visible && !was_visible) { du_screen_invalidate(&screen); owed=1; }
    if (ui.visible && (ui.dirty || owed || screen.cursor_dirty || screen.pointer_next)) {
        int e=present();
        lui_presented(&ui,e);
        owed=e!=0;
    }
    return owed;
}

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
    const uint32_t *portrait;
    load_portrait(&portrait);
    lgn_client_init(&logon_link,&lgn_client_ciuki,LGN_SERVICE_LOGON,LGN_ROLE_LOGON);
    lgn_client_init(&auth_link,&lgn_client_ciuki,LGN_SERVICE_AUTH,LGN_ROLE_ACCOUNT);
    lui_init(&ui,&host,portrait,machine_layout());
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
    lgn_log_ciuki("[logon-ui] trusted logon screen starting");
    int owed=1;
    for (;;) {
        struct ciuki_input_event events[32];
        int n=ciuki_input_read(N.input,events,32);
        owed=step(events,n,owed);
        sleep_ms(ui.visible ? (owed ? 10u : 20u) : 100u);
    }
}
