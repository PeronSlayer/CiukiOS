/* SPDX-License-Identifier: MIT
 * fx-15: the Windows 9x window-manager model (docs/design/
 * desktop-rendering-architecture.md, "fx-15"), every row against the
 * production desktop. Every frame on screen must equal a full redraw of
 * the current state (WM_PAINT semantics: what a change uncovers or alters
 * is invalidated and repainted before the next frame is shown).
 *
 * Presenters: the software upload, the 2D engine (screen COPY/FILL and
 * hardware pointer), the same engine with the f2-92 offscreen caches in
 * the T23 configuration of image e831e685 (caps=3, offscreen rows after
 * the scanout, pointer=hw), and the f2-101d command batches at 32 and
 * 16 bpp. The fx-2 occlusion harness (occlusion_test.c) supplies the
 * presenters, the full-composite comparison and the per-pixel oracle. */
#define DESKTOP_OCCLUSION_NO_MAIN
#include <ciuki/w32_diagnostics.h>
#include "occlusion_test.c"
#include "pointer_wait.h"
#include "../../../apps/libdeskui/textarea.h"
#include "../../../apps/dosbox/window.h"
#include <errno.h>
/* libreg/hardware.c (linked for autoplay_registry.c) asks the kernel for the device inventory: none here. */
int ciuki_devices(struct ciuki_devices_info *out) { (void)out; errno=ENODEV; return -1; }
#define fake_reset disk_ui_vfs_reset
#include "disk_ui_scenario.h"
#undef fake_reset
#include "../../../apps/accessories/mixer.h"

enum { WM_SOFTWARE, WM_ENGINE, WM_CACHE, WM_BATCH32, WM_BATCH16, WM_MODES };
static const char *const wm_names[WM_MODES]={"software","engine","engine+cache","batch32","batch16"};
static unsigned wm_mode;
static int wm_shell;
static unsigned wm_frames;
static uint64_t wm_clock;

/* ---- fake processes: the launcher, the protocol and the kernel's reap ---- */
enum { APP_FREE, APP_SPAWNING, APP_STARTED, APP_WINDOW, APP_PAINTED };
struct fake_app { int slot, channel, surface, stage, hung, v3, w, h; uint32_t pid, salt; };
static struct fake_app apps[DESK_CLIENTS];
static int next_fd;
static uint32_t next_pid;
/* Descriptors 10..126, reused once the desktop has closed and unmapped them,
 * so long sequences keep launching programs. */
static int take_fd(void)
{
    for (unsigned n=0;n<117;n++) { int fd=10+(next_fd++-10)%117; if (fake_fd_free(fd)) return fd; }
    assert(0); return -1;
}
static int fds_left(void) { int n=0; for (int fd=10;fd<127;fd++) n+=fake_fd_free(fd); return n; }
static void apps_forget_dropped(void)
{
    /* The desktop dropped a client (close, crash, EPIPE): its process ends. */
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct fake_app *a=&apps[k];
        if (a->stage==APP_FREE) continue;
        if (d.clients[a->slot].channel!=a->channel) a->stage=APP_FREE;
    }
}
static void wm_send(struct fake_app *a, struct ciuki_message *m)
{
    m->sender_pid=a->pid;
    desk_receive(&d,a->slot,m);
    apps_forget_dropped();
}
static void shell_message(struct ciuki_message *m, unsigned op, unsigned length)
{ desk_message(m,op,length); m->data[0]=DESK_SHELL_VERSION; m->data[2]=DESK_RESIZE_MINOR; }
/* The libdeskui startup order (apps/libdeskui/client.c window_open): HELLO
 * and CREATE_WINDOW with a fresh (zeroed) surface, the first frame later. */
static void app_create_window(struct fake_app *a)
{
    struct ciuki_message m;
    shell_message(&m,DESK_HELLO,4); wm_send(a,&m);
    if (a->stage==APP_FREE) return;
    /* libdeskui erases a fresh surface with the window class colour (fx-15). */
    a->surface=take_fd(); fake_surface(a->surface,(uint32_t)a->w,(uint32_t)a->h,desk_theme->face);
    static const char title[]="Program";
    unsigned t=sizeof(title)-1, n=16+t;
    shell_message(&m,DESK_CREATE_WINDOW,n+28); m.fd_count=1; m.fds[0]=a->surface;
    desk_put32(m.data+4,(uint32_t)a->w); desk_put32(m.data+8,(uint32_t)a->h); desk_put32(m.data+12,t);
    memcpy(m.data+16,title,t);
    desk_put32(m.data+n,DESK_RESIZABLE); desk_put32(m.data+n+4,64); desk_put32(m.data+n+8,48);
    desk_put32(m.data+n+12,2048); desk_put32(m.data+n+16,2048); desk_put32(m.data+n+20,1); desk_put32(m.data+n+24,1);
    wm_send(a,&m);
    if (a->stage!=APP_FREE) a->stage=APP_WINDOW;
}
static void app_paint(struct fake_app *a, unsigned x, unsigned y, unsigned w, unsigned h, uint32_t salt)
{
    struct desk_client *c=&d.clients[a->slot];
    if (!c->window || !c->pixels) return;
    uint32_t *p=(uint32_t *)c->pixels; unsigned cw=c->info.width, ch=c->info.height;
    if (x>=cw || y>=ch) return;
    if (x+w>cw) w=cw-x;
    if (y+h>ch) h=ch-y;
    for (unsigned yy=y;yy<y+h;yy++) for (unsigned xx=x;xx<x+w;xx++) p[yy*cw+xx]=(yy*92761u+xx*817u+salt)&0xffffffu;
    struct ciuki_message m; shell_message(&m,DESK_DAMAGE,24);
    desk_put32(m.data+4,x); desk_put32(m.data+8,y); desk_put32(m.data+12,w); desk_put32(m.data+16,h);
    wm_send(a,&m);
    if (a->stage==APP_WINDOW) a->stage=APP_PAINTED;
}
static void app_title(struct fake_app *a, const char *title)
{
    struct ciuki_message m; unsigned t=(unsigned)strlen(title);
    shell_message(&m,DESK_SET_TITLE,8+t); desk_put32(m.data+4,t); memcpy(m.data+8,title,t);
    wm_send(a,&m);
}
static void app_close(struct fake_app *a)
{ struct ciuki_message m; shell_message(&m,DESK_CLOSE,4); wm_send(a,&m); }
static void app_close_ack(struct fake_app *a, unsigned flags)
{ struct ciuki_message m; shell_message(&m,DESK_CLOSE_ACK,8); desk_put32(m.data+4,flags); wm_send(a,&m); }
static void app_exit(struct fake_app *a)
{
    /* The process dies: the kernel reaps it (waitpid), its channel closes. */
    uint32_t pid=a->pid;
    a->stage=APP_FREE;
    desk_child_exited(&d,pid,9);
    apps_forget_dropped();
}
static void app_answer_pings(void)
{
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct fake_app *a=&apps[k];
        if (a->stage<APP_WINDOW || a->hung || a->v3 || !d.clients[a->slot].ping_pending) continue;
        struct desk_client *c=&d.clients[a->slot];
        struct ciuki_message m; shell_message(&m,DESK_PONG,8); desk_put32(m.data+4,c->serial); wm_send(a,&m);
    }
}
static struct fake_app *last_app;
static int next_size_w, next_size_h;
static unsigned find_launches;
static char last_launch_arg[DESK_ARG_MAX+1];
/* d->launch: the fx-8 asynchronous launcher (desktop.c launch_program):
 * the slot exists at once, AppStarting shows, the process comes later. */
static int fake_launch(struct desktop *dd, const struct desk_program *program)
{
    if (!strcmp(program->name,"files") && dd->launch_arg && !strcmp(dd->launch_arg,"find:")) find_launches++;
    snprintf(last_launch_arg,sizeof(last_launch_arg),"%s",dd->launch_arg ? dd->launch_arg : "");
    int k=0; while (k<DESK_CLIENTS && apps[k].stage!=APP_FREE) k++;
    if (k==DESK_CLIENTS || fds_left()<8) { errno=EAGAIN; return -1; }
    struct fake_app *a=&apps[k]; memset(a,0,sizeof(*a));
    a->channel=take_fd(); fake_channel(a->channel);
    a->slot=desk_add_client(dd,a->channel);
    if (a->slot<0) { (void)fake_ops.close(a->channel); errno=ENOSPC; return -1; }
    struct desk_client *c=&dd->clients[a->slot];
    snprintf(c->application,sizeof(c->application),"%s",program->name);
    c->program=desk_program_kind(program->name);
    c->launch_origin=dd->launch_request.origin;
    c->fg_grant_ns=desk_fg_request_grants(dd) ? (dd->now_ns ? dd->now_ns : 1) : 0;   /* as desktop.c launch_bind (fx-xprocwin round 2) */
    c->awaiting_frame=desk_program_graphical(program->name);
    c->gfxdemo=!strcmp(program->name,"gfxdemo"); c->dosbox=!strcmp(program->name,"dosbox");
    c->launched_ns=c->launch_input_ns=dd->now_ns; c->spawn_pending=1;
    a->stage=APP_SPAWNING; a->pid=++next_pid; a->w=160+(int)(next_pid%5)*40; a->h=110+(int)(next_pid%3)*30;
    a->salt=next_pid*0x1f1f1fu;
    if (next_size_w) { a->w=next_size_w; a->h=next_size_h; next_size_w=next_size_h=0; }
    last_app=a;
    dd->launch_deferred=1;
    return 0;
}
static void app_spawned(struct fake_app *a)
{
    struct desk_client *c=&d.clients[a->slot];
    if (c->channel!=a->channel || !c->spawn_pending) { a->stage=APP_FREE; return; }
    c->spawn_pending=0; c->pid=a->pid; c->launched_ns=d.now_ns; a->stage=APP_STARTED;
    for (int k=0;k<DESK_CLIENTS;k++) if (!d.children[k].pid) { d.children[k].pid=a->pid; break; } /* launch_service */
    desk_cursor_update(&d);
}
static void app_step(struct fake_app *a)
{
    switch (a->stage) {
    case APP_SPAWNING: app_spawned(a); break;
    case APP_STARTED: app_create_window(a); break;
    case APP_WINDOW: app_paint(a,0,0,(unsigned)a->w,(unsigned)a->h,a->salt); break;
    default: break;
    }
}

/* A client scroll (ScrollWindowEx): retained rows move, the exposed strip
 * is new, the whole surface is reported. The engine's scroll detection
 * (compositor.c scroll_plan) turns it into a screen copy when exact. */
static void app_fill(struct fake_app *a, uint32_t colour)
{
    struct desk_client *c=&d.clients[a->slot]; uint32_t *p=(uint32_t *)c->pixels;
    for (unsigned k=0;k<c->info.width*c->info.height;k++) p[k]=colour;
    struct ciuki_message m; shell_message(&m,DESK_DAMAGE,24);
    desk_put32(m.data+12,c->info.width); desk_put32(m.data+16,c->info.height); wm_send(a,&m);
}
static void app_scroll(struct fake_app *a, int rows, uint32_t salt)
{
    struct desk_client *c=&d.clients[a->slot];
    if (!c->window || !c->pixels || a->stage<APP_PAINTED) return;
    uint32_t *p=(uint32_t *)c->pixels; unsigned w=c->info.width, h=c->info.height, n=(unsigned)(rows<0 ? -rows : rows);
    if (!n || n>=h) return;
    if (rows>0) { memmove(p,p+n*w,(size_t)(h-n)*w*4); for (unsigned k=(h-n)*w;k<h*w;k++) p[k]=(k*7631u+salt)&0xffffffu; }
    else { memmove(p+n*w,p,(size_t)(h-n)*w*4); for (unsigned k=0;k<n*w;k++) p[k]=(k*1483u+salt)&0xffffffu; }
    struct ciuki_message m; shell_message(&m,DESK_DAMAGE,24);
    desk_put32(m.data+12,w); desk_put32(m.data+16,h); wm_send(a,&m);
}
/* The graphics presenter (gfxdemo, DESK_GFX_FRAME): a scaled scene inside
 * the window plus an unscaled UI strip, one frame in flight. */
static uint32_t gfx_serial;
static void app_gfx(struct fake_app *a)
{
    struct desk_client *c=&d.clients[a->slot];
    if (!c->gfxdemo || !c->window || !c->pixels || c->gfx_pending || c->closing) return;
    uint32_t *p=(uint32_t *)c->pixels; unsigned w=c->info.width, h=c->info.height;
    unsigned sw=w/2-rnd(w/4), sh=h/2-rnd(h/4), vw=sw+rnd(w-sw), vh=sh+rnd(h-16-sh), x=rnd(w-vw+1), y=rnd(h-16-vh+1);
    for (unsigned yy=0;yy<sh;yy++) for (unsigned xx=0;xx<sw;xx++) p[(y+yy)*w+x+xx]=(yy*131u+xx*7u+gfx_serial*0x10101u)&0xffffffu;
    for (unsigned xx=0;xx<w;xx++) for (unsigned yy=h-16;yy<h;yy++) p[yy*w+xx]=(xx*3u+gfx_serial)&0xffffffu;
    struct ciuki_message m; shell_message(&m,DESK_GFX_FRAME,64);
    desk_put32(m.data+4,++gfx_serial); desk_put32(m.data+8,x); desk_put32(m.data+12,y);
    desk_put32(m.data+16,vw); desk_put32(m.data+20,vh); desk_put32(m.data+24,sw); desk_put32(m.data+28,sh);
    desk_put32(m.data+32,0); desk_put32(m.data+36,0); desk_put32(m.data+40,sw); desk_put32(m.data+44,sh);
    desk_put32(m.data+48,0); desk_put32(m.data+52,h-16); desk_put32(m.data+56,w); desk_put32(m.data+60,16);
    wm_send(a,&m);
    if (a->stage==APP_WINDOW) a->stage=APP_PAINTED;
}
/* ---- a v3 peer (the Win32 server, NetSurf): windows, popups, owners ---- */
static unsigned v3_generations[DESK_CLIENTS+1];
static int v3_live(void) { return v3_root>=0 && d.clients[v3_root].channel>=0 && d.clients[v3_root].version==DESK_V3_VERSION; }
static int v3_slot(unsigned id)
{
    for (int k=0;k<DESK_CLIENTS;k++) if (v3_live() && d.clients[k].v3_peer==(unsigned)v3_root+1 && d.clients[k].window &&
        d.clients[k].v3_id==id) return k;
    return -1;
}
static int v3_any(void)
{
    int list[DESK_CLIENTS], n=0;
    for (int k=0;k<DESK_CLIENTS;k++) if (v3_live() && d.clients[k].v3_peer==(unsigned)v3_root+1 && d.clients[k].window) list[n++]=k;
    return n ? list[rnd((unsigned)n)] : -1;
}
static int wm_v3_window_state(unsigned style, int owner, int x, int y, unsigned w, unsigned h, int state)
{
    if (!v3_live()) { v3_peer(take_fd()); memset(v3_generations,0,sizeof(v3_generations)); }
    unsigned id=1; while (id<=DESK_CLIENTS && v3_slot(id)>=0) id++;
    int used=0; for (int k=0;k<DESK_CLIENTS;k++) used+=d.clients[k].channel>=0 || d.clients[k].internal;
    if (id>DESK_CLIENTS || used>=DESK_CLIENTS-DESK_SYSTEM_SLOTS || fds_left()<8) return -1;   /* the program quota (desk_slot_available) */
    unsigned gen=++v3_generations[id];
    int fd=take_fd(); fake_surface(fd,w,h,0);
    struct ciuki_message m; v3msg(&m,DESK_CREATE_WINDOW,state<0 ? 40 : 48,id,gen); m.fd_count=1; m.fds[0]=fd;
    desk_put32(m.data+16,style); desk_put32(m.data+20,owner>=0 ? d.clients[owner].v3_id : 0);
    desk_put32(m.data+24,owner>=0 ? d.clients[owner].v3_generation : 0);
    desk_put32(m.data+28,(uint32_t)x); desk_put32(m.data+32,(uint32_t)y);
    desk_put32(m.data+36,w); desk_put32(m.data+40,h); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Wine",4);
    if (state>=0) {
        desk_put32(m.data+56,DESK_V3_CREATE_STATE_VERSION);
        desk_put32(m.data+60,(unsigned)state);
    }
    if (desk_v3_receive(&d,v3_root,&m)) return -1;   /* the desktop closed the refused surface (close_attachments) */
    int i=v3_slot(id); assert(i>=0); fill_pattern(i,id*0x070707u+gen);
    any_damage(i,0,0,w,h);
    return i;
}
static int wm_v3_window(unsigned style, int owner, int x, int y, unsigned w, unsigned h)
{ return wm_v3_window_state(style,owner,x,y,w,h,-1); }
static void wm_v3_create(void)
{
    unsigned style=rnd(4)==0 ? DESK_V3_POPUP : rnd(4)==0 ? DESK_V3_TOOL : DESK_V3_OVERLAPPED;
    if (!rnd(4)) style|=DESK_V3_TOPMOST;
    int owner=rnd(2) ? v3_any() : -1;
    int x=(int)rnd(d.width-60), y=(int)rnd(d.height-40);
    unsigned w=80+rnd(200), h=40+rnd(140);
    (void)wm_v3_window(style,owner,x,y,w,h);
}
static void wm_v3_place_at(int i, int x, int y, unsigned w, unsigned h, unsigned flags)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3msg(&m,DESK_V3_PLACE,28,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,(uint32_t)x); desk_put32(m.data+20,(uint32_t)y); desk_put32(m.data+24,w); desk_put32(m.data+28,h);
    desk_put32(m.data+32,1); desk_put32(m.data+36,flags); desk_put32(m.data+40,c->v3_style&(DESK_V3_STYLES&~DESK_V3_MODAL));
    (void)desk_v3_receive(&d,v3_root,&m);
}
static void wm_v3_style(int i, unsigned style)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3msg(&m,DESK_V3_PLACE,28,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,(uint32_t)c->frame.x); desk_put32(m.data+20,(uint32_t)c->frame.y);
    desk_put32(m.data+24,c->info.width); desk_put32(m.data+28,c->info.height); desk_put32(m.data+32,1);
    desk_put32(m.data+36,0); desk_put32(m.data+40,style);
    (void)desk_v3_receive(&d,v3_root,&m);
}
static void wm_v3_place(int i)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3msg(&m,DESK_V3_PLACE,28,c->v3_id,c->v3_generation);
    unsigned w=c->info.width+(rnd(3) ? 0 : rnd(40)), h=c->info.height+(rnd(3) ? 0 : rnd(30));
    desk_put32(m.data+16,(uint32_t)(rnd(2) ? c->frame.x : (int)rnd(d.width-60))); desk_put32(m.data+20,(uint32_t)(rnd(2) ? c->frame.y : (int)rnd(d.height-40)));
    desk_put32(m.data+24,w); desk_put32(m.data+28,h); desk_put32(m.data+32,1);
    desk_put32(m.data+36,rnd(3)==0 ? 2 : rnd(3)==0 ? 1 : 0); desk_put32(m.data+40,c->v3_style&(DESK_V3_STYLES&~DESK_V3_MODAL));
    (void)desk_v3_receive(&d,v3_root,&m);
}
static void wm_v3_activate(int i, unsigned focused)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3msg(&m,DESK_V3_ACTIVATE,8,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,focused); desk_put32(m.data+20,focused); (void)desk_v3_receive(&d,v3_root,&m);
}
static void wm_v3_close(int i)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3msg(&m,DESK_CLOSE,0,c->v3_id,c->v3_generation);
    (void)desk_v3_receive(&d,v3_root,&m);
}
static void wm_v3_title(int i)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; static const char t[]="Wine window";
    v3msg(&m,DESK_SET_TITLE,4+(unsigned)(sizeof(t)-1),c->v3_id,c->v3_generation);
    desk_put32(m.data+16,(uint32_t)(sizeof(t)-1)); memcpy(m.data+20,t,sizeof(t)-1); (void)desk_v3_receive(&d,v3_root,&m);
}
/* desktop shortcuts appearing and disappearing (an installer, f2-95's worker) */
static unsigned link_variant;
static int fake_links(struct desktop *dd, struct desk_link_entry *out, unsigned cap)
{
    (void)dd; unsigned n=link_variant%3;
    if (n>cap) n=cap;
    for (unsigned k=0;k<n;k++) {
        memset(&out[k],0,sizeof(out[k]));
        snprintf(out[k].launch.label,sizeof(out[k].launch.label),"Game %u",k+link_variant);
        snprintf(out[k].launch.target,sizeof(out[k].launch.target),"C:\\GAMES\\G%u.EXE",k);
        out[k].launch.show=1; out[k].desktop=1;
        snprintf(out[k].source,sizeof(out[k].source),"/Documents/Desktop/g%u.lnk",k);
    }
    return (int)n;
}
/* ---- the desktop folder and the Files drag data object (fx-19) ----
 * A read-only folder: /Documents/Desktop empty, and the data object a Files
 * window writes before DESK_DRAG_BEGIN (two items). Drops are never made
 * where they would start a transfer; the drag image, targets, highlight,
 * taskbar hover and cancel are what this harness compares. */
static const char drag_object[]="X\nF/Documents/report.txt\nD/Documents/Games\n";
static unsigned drag_offset;
static int g19_drop_fixture;
static int vfs_list(void *ctx, const char *path, unsigned flags, fm_emit emit, void *arg)
{
    (void)ctx; (void)flags;
    struct fm_meta dir={.type=FM_DIR};
    if (!strcmp(path,"/")) return emit("Documents",&dir,arg);
    if (!strcmp(path,"/Documents")) return emit("Desktop",&dir,arg);
    if (g19_drop_fixture && !strcmp(path,DESK_FOLDER)) {
        if (g19_drop_fixture==2) { struct fm_meta zip={.type=FM_FILE}; return emit("archive.zip",&zip,arg); }   /* fx-explorerperf round 6 */
        struct fm_meta app={.type=FM_FILE,.exec=1}; return emit("launcher.exe",&app,arg);
    }
    return 0;
}
static int vfs_stat(void *ctx, const char *path, struct fm_meta *meta)
{
    (void)ctx;
    if (!strcmp(path,"/") || !strcmp(path,"/Documents") || !strcmp(path,"/Documents/Desktop")) { *meta=(struct fm_meta){.type=FM_DIR}; return 0; }
    if (g19_drop_fixture && !strcmp(path,DESK_FOLDER "/launcher.exe")) { *meta=(struct fm_meta){.type=FM_FILE,.exec=1}; return 0; }
    if (g19_drop_fixture==2 && !strcmp(path,DESK_FOLDER "/archive.zip")) { *meta=(struct fm_meta){.type=FM_FILE}; return 0; }
    return -ENOENT;
}
static int vfs_refuse_path(void *ctx, const char *path) { (void)ctx; (void)path; return -EROFS; }
static int vfs_refuse_rename(void *ctx, const char *a, const char *b) { (void)ctx; (void)a; (void)b; return -EROFS; }
static int vfs_open(void *ctx, const char *path, int create)
{ (void)ctx; if (create || strcmp(path,DESK_DRAG_FILE)) return create ? -EROFS : -ENOENT; drag_offset=0; return 5; }
static int vfs_read(void *ctx, int fd, void *out, unsigned n)
{
    (void)ctx; (void)fd; unsigned left=(unsigned)sizeof(drag_object)-1-drag_offset; if (n>left) n=left;
    memcpy(out,drag_object+drag_offset,n); drag_offset+=n; return (int)n;
}
static int vfs_write(void *ctx, int fd, const void *in, unsigned n) { (void)ctx; (void)fd; (void)in; (void)n; return -EROFS; }
static int vfs_fd(void *ctx, int fd) { (void)ctx; (void)fd; return 0; }
static int vfs_metadata(void *ctx, const char *path, const struct fm_meta *meta) { (void)ctx; (void)path; (void)meta; return -EROFS; }
static const struct fm_vfs wm_vfs={NULL,vfs_list,vfs_stat,vfs_refuse_path,vfs_refuse_rename,vfs_refuse_path,vfs_refuse_path,
    vfs_open,vfs_read,vfs_write,vfs_fd,vfs_fd,vfs_metadata,NULL,NULL,NULL,NULL, .link_target = NULL};
/* ---- input as the hardware delivers it (desk_input) ---- */
static void pointer_to(int x, int y)
{
    if (x<0) x=0;
    if (y<0) y=0;
    if (x>=(int)d.width) x=(int)d.width-1;
    if (y>=(int)d.height) y=(int)d.height-1;
    /* fx-inuse round 2: screen-pixel destinations with the unscaled MouseKeys
     * motion (desktop_test.c pointer()); since fx-mouseaccel a relative
     * hardware count gets Windows 98 acceleration (speed 1: doubled past 6
     * mickeys), so a one-event move overshot and the click missed its target. */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=x-d.mouse_x,.value2=y-d.mouse_y,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
}
static void press(int code, int down)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=code,.value=down,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
}
static void click(int x, int y, int code) { pointer_to(x,y); press(code,1); press(code,0); }
static void key(int code, int value)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=value,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
}
static void tap(int code) { key(code,1); key(code,0); }
/* ---- fx-19: selection, rubber band, drag and drop as the user does them ---- */
static int on_icon(int x, int y)
{
    for (int k=0;k<d.sh.icon_count;k++) if (desk_contains(d.sh.icons[k].box,x,y)) return 1;
    return 0;
}
static int empty_point(int *x, int *y)
{
    for (unsigned n=0;n<40;n++) {
        int px=(int)rnd(d.width), py=DESK_TOPBAR+(int)rnd(d.height-DESK_BARS);
        if (desk_hit(&d,px,py)<0 && !on_icon(px,py) && !desk_start_contains(&d,px,py)) { *x=px; *y=py; return 1; }
    }
    return 0;
}
static void icon_point(int k, int *x, int *y) { struct desk_box b=d.sh.icons[k].box; *x=b.x+b.w/2; *y=b.y+20; }
static void app_accept_files(struct fake_app *a, unsigned on)
{ struct ciuki_message m; shell_message(&m,DESK_ACCEPT_FILES,8); desk_put32(m.data+4,on); wm_send(a,&m); }
/* A Files window starts a shell drag: the press reaches it (routed
 * button), it writes the data object and sends DESK_DRAG_BEGIN. */
static int files_drag_begin(struct fake_app *a, unsigned button)
{
    struct desk_client *c=&d.clients[a->slot];
    if (!c->window || c->minimized || c->program!=DESK_APP_FILES || d.sh.dnd.active) return 0;
    struct desk_box b=desk_content(c);
    if (b.w<20 || b.h<20) return 0;
    pointer_to(b.x+b.w/2,b.y+b.h/2);
    if (desk_hit(&d,d.mouse_x,d.mouse_y)!=a->slot) return 0;
    press(button==2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT,1);
    struct ciuki_message m; shell_message(&m,DESK_DRAG_BEGIN,12); desk_put32(m.data+4,button); desk_put32(m.data+8,2); wm_send(a,&m);
    return d.sh.dnd.active;
}
static void serve_launches(void)
{
    /* desktop.c launch_pending: a Programs menu item runs at the next turn. */
    if (d.action>=0) {
        unsigned selected=(unsigned)d.action; d.action=-1;
        if (selected<d.program_count) (void)desk_task_launch(&d,d.programs[selected].name,NULL);
    }
}
/* One service turn of desktop.c's loop: heartbeat (PINGs, animation),
 * shell tick (tooltips, notifications), queued launches, client flushes. */
static void turn(uint64_t ns)
{
    wm_clock+=ns; d.now_ns=wm_clock;
    desk_heartbeat(&d,d.now_ns);
    if (d.shell) { desk_shell_tick(&d); desk_links_refresh(&d); desk_access_tick(&d); }
    serve_launches();
    for (int k=0;k<DESK_CLIENTS;k++) desk_flush(&d,k);
    apps_forget_dropped();
    fake_sent=0;
    /* desktop.c shell_service serves Shut Down; the harness declines it. */
    if (d.power.state) desk_power_cancel(&d);
    d.sh.want_power=0;
}

/* ---- frames ---- */
static unsigned seen_band, seen_drag, seen_drag_menu, seen_drop_lit, seen_multi, seen_files_drag;
static void wm_frame(const char *what)
{
    if (d.shell) {
        unsigned marked=0; for (int k=0;k<d.sh.icon_count;k++) marked+=desk_shell_icon_marked(&d,k)!=0;
        seen_band+=d.sh.band!=0; seen_drag+=d.sh.dnd.active && !d.sh.dnd.menu; seen_drag_menu+=d.sh.dnd.active && d.sh.dnd.menu;
        seen_drop_lit+=d.sh.dnd.active && d.sh.dnd.drop_index>=0; seen_multi+=marked>1; seen_files_drag+=d.sh.dnd.active && d.sh.dnd.source>=0;
    }
    snprintf(step_name,sizeof(step_name),"%s",what);
    if (wm_mode>=WM_BATCH32) batch_frame(); else redraw();
    /* A saver intentionally covers every application. Full-scene oracle still runs. */
    if (!d.animation.active && !d.saver_active) visible_oracle();
    frames_checked++; wm_frames++;
    if (wm_mode==WM_CACHE && !d.damage.count && !d.move_damage.count && !d.present_damage.count)
        for (unsigned k=0;k<64;k++) { wm_clock+=40000000ull; if (!desk_accel_cache_step(&d,wm_clock)) break; }
}
static const char *const wm_programs[]={"files","ciuknote","control","netsurf","dosbox","calc","tasks","terminal","gfxdemo","printers","mixer","resmeter","viewer","serial"};
static void wm_begin(unsigned m, int shell)
{
    wm_mode=m; wm_shell=shell; g19_drop_fixture=0;
    mode=m==WM_SOFTWARE ? MODE_SOFTWARE : m==WM_ENGINE || m==WM_CACHE ? MODE_ENGINE : m==WM_BATCH32 ? MODE_BATCH32 : MODE_BATCH16;
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=m>=WM_BATCH32 ? packed_upload : upload;
    desk_init(&d,&ops,640,480); d.display=7; d.mouse_x=600; d.mouse_y=12;
    pixel_bpp=m==WM_BATCH16 ? 16 : 32;
    /* T23 e831e685: 1024x768 with offscreen rows 768..1280 (two thirds of
     * the screen again): the background never fits, windows do. */
    unsigned rows=m==WM_CACHE ? d.height+d.height*2/3 : d.height+2;
    d.pixels=calloc((size_t)d.width*d.height,4); scanout=calloc((size_t)d.width*rows,4);
    assert(d.pixels && scanout);
    caps=0; shown=fail_copy=fail_cursor=fail_fill=fail_write=0; vram_first=vram_end=0;
    if (m==WM_ENGINE || m==WM_CACHE) {
        caps=3; d.accel=service;
        if (m==WM_CACHE) { vram_first=d.height; vram_end=rows; }
        desk_accel_reset(&d,55); assert(d.hw_cursor);
        if (m==WM_CACHE) assert(d.vram_end==rows);
    }
    if (m>=WM_BATCH32) {
        caps=1; vram_first=d.height; vram_end=d.height+2; d.display_info=format_info; d.lfb_bytes_per_pixel=pixel_bpp/8;
        d.accel=m==WM_BATCH16 ? service16 : service; d.commands=commands_info; d.batch=batch_service; d.fence=fence_service;
        desk_accel_reset(&d,55); assert(d.hw_cursor && d.hw_colour_cursor);
    }
    memset(apps,0,sizeof(apps)); next_fd=10; next_pid=100; wm_clock=1000000000ull; d.now_ns=wm_clock;
    d.launch=fake_launch; v3_root=-1; link_variant=0; gfx_serial=0;
    /* fx-xprocwin round 2: the rows describe drawing; which activation the
     * foreground lock refuses is v3_test.c's (xprocwin_foreground_lock). Here
     * the lock time-out is 0 (ForegroundLockTimeout=0, Microsoft KB 886217),
     * so every activation a row asks for is granted, as before the lock. */
    d.fg.timeout_ms=0;
    if (shell) d.v3_links_list=fake_links;
    for (unsigned k=0;k<sizeof(wm_programs)/sizeof(*wm_programs);k++) {
        snprintf(d.programs[k].name,sizeof(d.programs[k].name),"%s",wm_programs[k]);
        snprintf(d.programs[k].path,sizeof(d.programs[k].path),"/Programs/%s",wm_programs[k]);
    }
    d.program_count=sizeof(wm_programs)/sizeof(*wm_programs);
    if (shell) {
        desk_shell_enable(&d);
        snprintf(d.sh.cfg.wallpaper,sizeof(d.sh.cfg.wallpaper),"builtin:%s",desk_builtin_wallpapers[0].id);
        desk_shell_apply(&d); assert(!desk_shell_wallpaper_update(&d));
        d.sh.mixer_state=2;
        assert(!desk_folder_init(&d,&wm_vfs));
    }
    wm_frame("begin");
}
static void wm_end(void)
{
    desk_shell_drag_cancel(&d);
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    desk_folder_destroy(&d);desk_shell_reset(&d); free(d.sh.band_original); d.sh.band_original=NULL; d.sh.band_capacity=0;
    desk_pointer_release(&d); desk_render_release(&d); free(d.pixels); free(scanout);
    sh_icons_free(&d); free(d.sh.wall); free(d.sh.background); free(d.v3_links); free(d.sh.autoplay.workspace);   /* fx-bigfolders: icons own their strings */
    d.sh.icons=NULL; d.sh.wall=NULL; d.sh.background=NULL; d.v3_links=NULL; d.sh.autoplay.workspace=NULL;
    vram_first=vram_end=0;
    assert(!fake_live());
}

/* ---- randomized sequences over every row of the model ---- */
static struct fake_app *random_app(int stage)
{
    int list[DESK_CLIENTS], n=0;
    for (int k=0;k<DESK_CLIENTS;k++) if (apps[k].stage>=stage && apps[k].stage!=APP_FREE) list[n++]=k;
    return n ? &apps[list[rnd((unsigned)n)]] : NULL;
}
static int random_window(void)
{
    int list[DESK_CLIENTS], n=0;
    for (int k=0;k<DESK_CLIENTS;k++) if (d.clients[k].window) list[n++]=k;
    return n ? list[rnd((unsigned)n)] : -1;
}
static void random_point_on(struct desk_box b, int *x, int *y)
{ *x=b.x+(int)rnd((unsigned)(b.w>0 ? b.w : 1)); *y=b.y+(int)rnd((unsigned)(b.h>0 ? b.h : 1)); }
static void wm_fuzz(unsigned m, unsigned run)
{
    seed=run*104729u+m*7u+3u; fuzzing=1;
    wm_begin(m,1);
    char what[96];
    for (unsigned step=0;step<240;step++) {
        unsigned op=rnd(48);
        snprintf(what,sizeof(what),"fuzz run=%u step=%u op=%u",run,step,op);
        snprintf(step_name,sizeof(step_name),"%s",what);
        if (getenv("WM_TRACE")) fprintf(stderr,"%s %s focus=%d levels=%d\n",wm_names[m],what,d.focus,d.sh.levels);
        struct fake_app *a; int w, x, y;
        switch (op) {
        case 0: /* Start menu, a program from it */
            click(DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2,CIUKI_BUTTON_LEFT); break;
        case 1: /* anywhere: menus, icons, task buttons, tray, windows */
            click((int)rnd(d.width),(int)rnd(d.height),rnd(4) ? CIUKI_BUTTON_LEFT : CIUKI_BUTTON_RIGHT); break;
        case 2: /* hover (menus, tooltips, title buttons) */
            pointer_to((int)rnd(d.width),(int)rnd(d.height)); break;
        case 3: if ((a=random_app(APP_SPAWNING))) app_step(a); break;
        case 4: if ((a=random_app(APP_PAINTED))) {
                    unsigned ww=1+rnd((unsigned)a->w), hh=1+rnd((unsigned)a->h);
                    app_paint(a,rnd((unsigned)a->w),rnd((unsigned)a->h),ww,hh,rnd(0xffffff));
                } break;
        case 5: if ((a=random_app(APP_WINDOW)) && !rnd(3)) app_close(a); break;
        case 6: if ((a=random_app(APP_SPAWNING)) && !rnd(3)) app_exit(a); break;
        case 7: if ((a=random_app(APP_WINDOW))) app_title(a,rnd(2) ? "Renamed program" : "Program"); break;
        case 8: /* drag a title bar */
            if ((w=random_window())>=0) {
                struct desk_box f=d.clients[w].frame; random_point_on((struct desk_box){f.x+30,f.y+4,f.w-110,DESK_TITLE-8},&x,&y);
                pointer_to(x,y); press(CIUKI_BUTTON_LEFT,1);
                for (unsigned k=0;k<1+rnd(4);k++) pointer_to(d.mouse_x+(int)rnd(81)-40,d.mouse_y+(int)rnd(61)-30);
                if (rnd(3)) press(CIUKI_BUTTON_LEFT,0);
            } break;
        case 9: /* title buttons and borders */
            if ((w=random_window())>=0) {
                struct desk_client *c=&d.clients[w];
                struct desk_box b=rnd(3)==0 ? desk_close_box(c) : rnd(2) ? desk_min_box(c) : desk_shade_box(c);
                if (b.w>0) { random_point_on(b,&x,&y); click(x,y,CIUKI_BUTTON_LEFT); }
            } break;
        case 10: /* Alt+Tab, Alt+Esc, Alt+F4, Ctrl+Esc, Esc, Win */
            x=(int)rnd(6); if (getenv("WM_TRACE")) fprintf(stderr," keys %d\n",x);
            switch (x) {
            case 0: key(0x38,1); tap(DU_KEY_TAB); if (rnd(2)) tap(DU_KEY_TAB); key(0x38,0); break;
            case 1: key(0x38,1); tap(DU_KEY_ESC); key(0x38,0); break;
            case 2: key(0x38,1); tap(DU_KEY_F4); key(0x38,0); break;
            case 3: key(0x1d,1); tap(DU_KEY_ESC); key(0x1d,0); break;
            case 4: tap(DU_KEY_ESC); break;
            default: tap(0x15b); break;
            } break;
        case 11: /* menu keyboard */
            tap(rnd(3)==0 ? DU_KEY_ENTER : rnd(2) ? DU_KEY_DOWN : DU_KEY_RIGHT); break;
        case 12: turn(16666667ull); break;
        case 13: turn(150000000ull+rnd(600)*1000000ull); break; /* tooltips, animations */
        case 14: if (!rnd(6)) turn(5100000000ull); break;        /* PING deadlines */
        case 15: if (!rnd(3)) desk_shell_notify(&d,"Notice","Something happened",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS); break;
        case 16: if (!rnd(4)) desk_internal_open(&d,rnd(2) ? DESK_INTERNAL_RUN : DESK_INTERNAL_ABOUT); break;
        case 17: if (!rnd(4)) desk_shell_message(&d,"Programs","A message.",rnd(2)); break;
        case 18: /* double click (title zoom, icon open) */
            x=(int)rnd(d.width); y=(int)rnd(d.height);
            click(x,y,CIUKI_BUTTON_LEFT); click(x,y,CIUKI_BUTTON_LEFT); break;
        case 19: if ((a=random_app(APP_WINDOW))) a->hung=!a->hung; break;
        case 20: if ((a=random_app(APP_WINDOW)) && !rnd(2)) { app_close_ack(a,0); } break;
        case 21: /* resize from the bottom-right grip */
            if ((w=random_window())>=0 && d.clients[w].resizable && !d.clients[w].internal) {
                struct desk_box f=d.clients[w].frame;
                pointer_to(f.x+f.w-2,f.y+f.h-2); press(CIUKI_BUTTON_LEFT,1);
                pointer_to(d.mouse_x+(int)rnd(61)-30,d.mouse_y+(int)rnd(41)-20); press(CIUKI_BUTTON_LEFT,0);
            } break;
        case 24: if (!rnd(2)) wm_v3_create(); break;
        case 25: if ((w=v3_any())>=0) wm_v3_place(w); break;
        case 26: if ((w=v3_any())>=0) wm_v3_activate(w,rnd(4)!=0); break;
        case 27: if ((w=v3_any())>=0 && !rnd(3)) wm_v3_close(w); break;
        case 28: if ((w=v3_any())>=0) {
                     if (rnd(3)) { fill_pattern(w,rnd(0xffffff)); any_damage(w,0,0,d.clients[w].info.width,d.clients[w].info.height); }
                     else if (rnd(2)) v3_window_order(w,rnd(3)==0 ? DESK_V3_ORDER_BOTTOM : rnd(2) ? DESK_V3_ORDER_TOPMOST : DESK_V3_ORDER_NOTOPMOST);
                     else wm_v3_title(w);
                 } break;
        case 29: if (v3_live() && !rnd(12)) { if (rnd(2)) desk_drop_client(&d,v3_root); else desk_child_exited(&d,d.clients[v3_root].pid,9); } break;
        case 30: if ((a=random_app(APP_PAINTED))) app_scroll(a,(int)rnd(41)-20,rnd(0xffffff)); break;
        case 31: if ((a=random_app(APP_WINDOW))) app_gfx(a); break;
        case 32: if (!rnd(8)) { /* a DOS game ran full screen and returned the display (desktop.c display_poll) */
                     for (size_t k=0;k<(size_t)d.width*d.height;k++) scanout[k]=(uint32_t)(k*2654435761u);
                     desk_accel_reset(&d,55);
                     struct ciuki_input_event e={.type=CIUKI_INPUT_RESYNC,.monotonic_ns=d.now_ns}; desk_input(&d,&e);
                 } break;
        case 33: if (!rnd(4)) { link_variant++; d.v3_links_next=0; } break;
        case 34: if (!rnd(10)) { desk_theme_use(cfg_theme_names[rnd(CFG_THEMES)]); desk_theme_changed(&d); } break;
        case 35: if (!rnd(3)) { /* launch a program from Programs > the menu's action */
                     d.action=(int)rnd(d.program_count);
                 } break;
        case 36: /* fx-19: drag desktop icons (left or right button), over windows, taskbar, desktop */
            if (d.sh.icon_count && !d.sh.dnd.active) {
                icon_point((int)rnd((unsigned)d.sh.icon_count),&x,&y);
                if (desk_hit(&d,x,y)>=0) break;
                unsigned button=rnd(4) ? CIUKI_BUTTON_LEFT : CIUKI_BUTTON_RIGHT;
                pointer_to(x,y); press((int)button,1);
                for (unsigned k=0;k<2+rnd(5);k++) { pointer_to((int)rnd(d.width),(int)rnd(d.height)); turn(16666667ull); wm_frame(what); }
                if (!rnd(4)) tap(DU_KEY_ESC);
                if (rnd(5)) press((int)button,0);
            } break;
        case 37: /* fx-19: rubber band, plain, Ctrl or Shift; sometimes left open */
            if (!d.sh.dnd.active && empty_point(&x,&y)) {
                int mod=rnd(3)==0 ? 0x1d : rnd(2) ? 0x2a : 0;
                if (mod) key(mod,1);
                pointer_to(x,y); press(CIUKI_BUTTON_LEFT,1);
                for (unsigned k=0;k<1+rnd(4);k++) { pointer_to(d.mouse_x+(int)rnd(181)-90,d.mouse_y+(int)rnd(141)-70); turn(16666667ull); wm_frame(what); }
                if (rnd(5)) press(CIUKI_BUTTON_LEFT,0);
                if (mod) key(mod,0);
            } break;
        case 38: /* fx-19: keyboard selection on the desktop */
            if (!d.sh.dnd.active && empty_point(&x,&y)) {
                click(x,y,CIUKI_BUTTON_LEFT);
                switch (rnd(5)) {
                case 0: key(0x1d,1); tap(0x1e); key(0x1d,0); break;
                case 1: tap(rnd(2) ? DU_KEY_DOWN : DU_KEY_RIGHT); break;
                case 2: key(0x2a,1); tap(DU_KEY_DOWN); key(0x2a,0); break;
                case 3: key(0x1d,1); tap(DU_KEY_UP); tap(DU_KEY_SPACE); key(0x1d,0); break;
                default: tap(DU_KEY_ESC); break;
                }
            } break;
        case 39: /* fx-19: a Files window drags two items: image, targets, highlight */
            a=NULL;
            for (int k=0;k<DESK_CLIENTS && !a;k++) if (apps[k].stage!=APP_FREE && !strcmp(d.clients[apps[k].slot].application,"files")) a=&apps[k];
            if (!a) { (void)desk_task_launch(&d,"files",NULL); break; }
            /* the Files window finishes starting first */
            for (unsigned k=0;k<3 && a->stage!=APP_FREE && a->stage<APP_PAINTED;k++) app_step(a);
            if (a->stage!=APP_PAINTED) break;
            if (a) {
                unsigned button=rnd(4) ? 1 : 2;
                if (!files_drag_begin(a,button)) { press(button==2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT,0); break; }
                for (unsigned k=0;k<2+rnd(5);k++) {
                    if (rnd(3)==0 && d.sh.icon_count>2) { icon_point(2,&x,&y); pointer_to(x,y); }   /* over the Trash */
                    else pointer_to((int)rnd(d.width),(int)rnd(d.height));
                    turn(16666667ull); wm_frame(what);
                }
                if (rnd(3)) tap(DU_KEY_ESC);
                else { pointer_to((int)rnd(d.width),(int)rnd(DESK_TOPBAR)); press(button==2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT,0); }
                if (d.sh.dnd.active) tap(DU_KEY_ESC);
            } break;
        case 40: if ((a=random_app(APP_PAINTED))) app_accept_files(a,rnd(2)); break;
        case 41: if (d.sh.dnd.active || d.sh.band) turn(1100000000ull); break; /* taskbar hover during a drag */
        case 42: /* G4: the taskbar menu on the empty bar or the top bar; an item by arrow, access key, click or none */
            if (!d.sh.dnd.active) {
                x=(int)rnd(d.width); y=rnd(2) ? (int)d.height-DESK_TASKBAR_H+(int)rnd(DESK_TASKBAR_H) : (int)rnd(DESK_TOPBAR);
                click(x,y,CIUKI_BUTTON_RIGHT);
                if (d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASKBAR) {
                    static const int letters[]={0x2e,0x23,0x2f,0x32,0x16,0x13};
                    switch (rnd(5)) {
                    case 0: tap(DU_KEY_DOWN); tap(DU_KEY_DOWN); wm_frame(what); tap(DU_KEY_ENTER); break;
                    case 1: tap(letters[rnd(6)]); break;
                    case 2: { struct sh_menu *menu=&d.sh.menus[0]; unsigned k=rnd((unsigned)menu->count); y=menu->box.y+3;
                              for (unsigned j=0;j<k;j++) y+=menu->items[j].flags&SH_ITEM_SEPARATOR ? SH_SEPARATOR : menu->row_h;
                              pointer_to(menu->box.x+20,y+4); wm_frame(what); press(CIUKI_BUTTON_LEFT,1); press(CIUKI_BUTTON_LEFT,0); } break;
                    default: tap(DU_KEY_ESC); break;
                    }
                }
            } break;
        case 43: /* G4: Win+D, Win+M, Shift+Win+M, Alt+M */
            if (!d.sh.dnd.active) { switch (rnd(4)) {
            case 0: key(0x15b,1); tap(0x20); key(0x15b,0); break;
            case 1: key(0x15c,1); tap(0x32); key(0x15c,0); break;
            case 2: key(0x2a,1); key(0x15b,1); tap(0x32); key(0x15b,0); key(0x2a,0); break;
            default: key(0x38,1); tap(0x32); key(0x38,0); break;
            } } break;
        case 44: /* G4: the taskbar's keyboard focus */
            if (!d.sh.dnd.active) { switch (rnd(6)) {
            case 0: key(0x15b,1); tap(DU_KEY_TAB); key(0x15b,0); break;
            case 1: key(0x1d,1); tap(DU_KEY_ESC); key(0x1d,0); tap(DU_KEY_ESC); break;
            case 2: tap(rnd(2) ? DU_KEY_TAB : DU_KEY_RIGHT); break;
            case 3: tap(DU_KEY_ENTER); break;
            case 4: tap(DU_KEY_ESC); break;
            default: tap(0x15d); break;
            } } break;
        case 45: /* G4: Alt+F6, the Menu key, Shift+F10, F3 */
            if (!d.sh.dnd.active) { switch (rnd(4)) {
            case 0: key(0x38,1); tap(0x40); key(0x38,0); break;
            case 1: tap(0x15d); break;
            case 2: key(0x2a,1); tap(DU_KEY_F10); key(0x2a,0); break;
            default: tap(0x3d); break;
            } } break;
        case 46: /* G4: the caption icon (Ciuki Blue draws one): menu, or a double click closes */
            if ((w=random_window())>=0 && !d.sh.dnd.active) {
                struct desk_box icon=desk_caption_icon_box(&d,&d.clients[w]);
                if (icon.w) { click(icon.x+8,icon.y+8,CIUKI_BUTTON_LEFT); if (!rnd(3)) click(icon.x+8,icon.y+8,CIUKI_BUTTON_LEFT); }
            } break;
        case 47: /* G4: Win+E, Win+R, Win+F, Win+Break, Win+F1 */
            if (!d.sh.dnd.active) {
                static const int chords[]={0x12,0x13,0x21,0x200,0x3b};
                key(0x15b,1); tap(chords[rnd(5)]); key(0x15b,0);
            } break;
        
        default: break;
        }
        app_answer_pings();
        apps_forget_dropped();
        if (rnd(3)) { turn(16666667ull); wm_frame(what); }
    }
    turn(16666667ull); wm_frame("fuzz final");
    fuzzing=0; wm_end();
}
/* ---- the model's rows, one deterministic scenario each (all presenters) ---- */
static char row_step[96];
static const char *row_name;
static void step(const char *what) { snprintf(row_step,sizeof(row_step),"%s: %s",row_name,what); turn(16666667ull); wm_frame(row_step); }
static struct fake_app *app_open(const char *name, int w, int h, int x, int y)
{
    next_size_w=w; next_size_h=h; last_app=NULL;
    int r=desk_task_launch(&d,name,NULL); assert(r==0 && last_app);
    struct fake_app *a=last_app;
    app_spawned(a); app_create_window(a); assert(a->stage==APP_WINDOW);
    if (x>=0) desk_move(&d,a->slot,x,y);
    app_paint(a,0,0,(unsigned)a->w,(unsigned)a->h,a->salt);
    return a;
}
/* fx-launchfb: production cursor/lifecycle and presentation on every backend. */
static void feedback_at(int x,int y,unsigned expected)
{
    pointer_to(x,y); desk_cursor_update(&d);
    assert(d.cursor_shape==expected);
}
static void row_feedback_native(unsigned m)
{
    row_name="launch feedback native"; wm_begin(m,1);
    assert(!desk_task_launch(&d,"calc",NULL)); struct fake_app *a=last_app;
    step("request"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    app_spawned(a); app_create_window(a); step("window before damage");
    assert(d.cursor_shape==DESK_CURSOR_ARROW_BUSY);
    app_paint(a,0,0,a->w,a->h,a->salt);
    feedback_at(600,430,DESK_CURSOR_ARROW_BUSY); /* damage is not presentation */
    desk_animation_finish(&d);   /* fx-deskopen: the window is presented when its zoom ends */
    step("first successful presentation");
    feedback_at(600,430,DESK_CURSOR_ARROW); step("feedback ended"); wm_end();
}
static void row_feedback_dos(unsigned m)
{
    row_name="launch feedback DOS"; wm_begin(m,1);
    assert(!desk_task_launch(&d,"dosbox","C:\\GAME.COM")); struct fake_app *a=last_app;
    step("DOS Box queued"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    app_spawned(a); app_create_window(a); app_paint(a,0,0,a->w,a->h,a->salt);
    desk_animation_finish(&d);   /* fx-deskopen: presented when its zoom ends */
    step("DOS Box presented"); feedback_at(600,430,DESK_CURSOR_ARROW); step("ended"); wm_end();
}
static void row_feedback_failure(unsigned m)
{
    row_name="launch feedback failure"; wm_begin(m,1);
    assert(!desk_task_launch(&d,"calc",NULL)); struct fake_app *a=last_app;
    step("queued"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    desk_drop_client(&d,a->slot); step("spawn failure drops reserved slot");
    feedback_at(600,430,DESK_CURSOR_ARROW);
    assert(desk_task_launch(&d,"missing",NULL)==-ENOENT); step("lookup failure");
    assert(d.cursor_shape==DESK_CURSOR_ARROW); wm_end();
}
static void row_feedback_timeout(unsigned m)
{
    row_name="launch feedback timeout"; wm_begin(m,1);
    assert(!desk_task_launch(&d,"calc",NULL));
    step("queued"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    turn(5000000000ull); step("spawn still pending after timeout");
    feedback_at(600,430,DESK_CURSOR_ARROW); wm_end();
}
static void row_feedback_overlap(unsigned m)
{
    row_name="launch feedback overlap"; wm_begin(m,1);
    assert(!desk_task_launch(&d,"calc",NULL)); struct fake_app *a=last_app;
    assert(!desk_task_launch(&d,"dosbox",NULL)); struct fake_app *b=last_app;
    step("two pending"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    app_spawned(a); app_create_window(a); app_paint(a,0,0,a->w,a->h,a->salt);
    desk_animation_finish(&d);   /* fx-deskopen: presented when its zoom ends */
    step("one presented"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    desk_drop_client(&d,b->slot); step("second process exits before window");
    feedback_at(600,430,DESK_CURSOR_ARROW); step("ended"); wm_end();
}
static void row_feedback_precedence(unsigned m)
{
    row_name="launch feedback cursor precedence"; wm_begin(m,1);
    struct fake_app *a=app_open("files",240,160,160,70); step("existing window");
    assert(!desk_task_launch(&d,"calc",NULL)); step("new launch");
    struct desk_client *c=&d.clients[a->slot]; struct desk_box b=desk_content(c);
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW_BUSY); step("over default arrow");
    c->cursor=DESK_CURSOR_TEXT;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_TEXT); step("application text wins");
    c->cursor=DESK_CURSOR_HAND;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_HAND); step("application link wins");
    c->cursor=DESK_CURSOR_BUSY;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_BUSY); step("application busy wins");
    feedback_at(c->frame.x+60,c->frame.y+8,DESK_CURSOR_ARROW_BUSY); step("over system title bar");
    feedback_at(c->frame.x+2,c->frame.y+c->frame.h/2,DESK_CURSOR_RESIZE_EW); step("resize wins");
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,160,70,240,160); assert(v>=0);
    c=&d.clients[v]; b=desk_content(c);
    c->cursor=DESK_CURSOR_ARROW; c->v3_cursor=1; c->v3_cursor_valid=1;
    if (!c->v3_cursor_pixels) c->v3_cursor_pixels=calloc(4,sizeof(*c->v3_cursor_pixels));
    assert(c->v3_cursor_pixels);
    for (unsigned k=0;k<1024;k++) c->v3_cursor_pixels[0][k]=0xff804020u;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW);
    assert(d.v3_cursor_id==1 && !d.v3_cursor_hidden); step("custom visible cursor wins");
    c->v3_visibility=-1;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW);
    assert(d.v3_cursor_id==1 && d.v3_cursor_hidden); step("custom hidden cursor wins");
    c->v3_cursor=0;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW);
    assert(!d.v3_cursor_id && d.v3_cursor_hidden); step("negative visibility wins");
    c->v3_visibility=0; c->v3_pointer=DESK_V3_HIDDEN;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW);
    assert(d.v3_cursor_hidden); step("hidden pointer flag wins");
    c->v3_pointer=0;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW_BUSY);
    assert(!d.v3_cursor_id && !d.v3_cursor_hidden); step("default arrow resumes feedback");
    d.v3_lease_state=1;
    feedback_at(b.x+20,b.y+20,DESK_CURSOR_ARROW); /* no startup cursor while full screen owns the display */
    feedback_at(600,430,DESK_CURSOR_ARROW);
    d.v3_lease_state=0;
    feedback_at(600,430,DESK_CURSOR_ARROW_BUSY); step("feedback resumes after full-screen ownership");
    wm_end();
}
static void feedback_presented(struct desktop *dd,uint32_t pid)
{
    (void)pid; dd->launch_remote_count=0; dd->launch_remote_until=0;
}
static void row_feedback_win32(unsigned m)
{
    row_name="launch feedback Win32"; wm_begin(m,1);
    d.launch_remote_count=1; d.launch_remote_until=d.now_ns+5000000000ull;
    step("kernel reports child before USER connects"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    struct fake_app *a=app_open("netsurf",240,160,160,70);
    struct desk_client *c=&d.clients[a->slot]; c->launch_feedback_remote=1;
    d.launch_presented=feedback_presented;
    feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    desk_animation_finish(&d);   /* fx-deskopen: presented when its zoom ends */
    step("Win32 first window presented");
    feedback_at(600,430,DESK_CURSOR_ARROW); step("kernel completion observed");
    d.launch_remote_count=1; d.launch_remote_until=d.now_ns+5000000000ull;
    step("another child"); feedback_at(600,430,DESK_CURSOR_ARROW_BUSY);
    d.launch_remote_count=0; step("child exits or first input idle");
    feedback_at(600,430,DESK_CURSOR_ARROW); wm_end();
}
static void row_create(unsigned m)
{
    /* Window created: CREATE_WINDOW shows frame and (erased) client area at
     * once, above everything it covers, the activation moves to it; the
     * first frame follows. Also during a drag and with the Start menu open. */
    row_name="create"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,160,60); step("first window");
    struct desk_box icon=d.sh.icons[0].box; click(icon.x+icon.w/2,icon.y+20,CIUKI_BUTTON_LEFT);
    assert(d.focus<0 && d.sh.icon_selected==0); step("desktop icon selected, outline shown");
    next_size_w=260; next_size_h=180; assert(!desk_task_launch(&d,"ciuknote",NULL)); struct fake_app *b=last_app;
    step("AppStarting: slot without a window");
    app_spawned(b); step("process created");
    d.cascade=7; /* the cascade slot clear of the icon column */
    app_create_window(b); assert(d.focus==b->slot); step("window created over the desktop icon (outline cleared)");
    app_paint(b,0,0,(unsigned)b->w,(unsigned)b->h,b->salt); step("first frame");
    turn(600000000ull); click(icon.x+icon.w/2,icon.y+20,CIUKI_BUTTON_LEFT); assert(d.focus<0); step("icon selected again");
    struct desk_box fa=d.clients[a->slot].frame; click(fa.x+fa.w/2,fa.y+8,CIUKI_BUTTON_LEFT); assert(d.focus==a->slot);
    step("a window activated: the icon's focus outline goes");
    struct desk_box f=d.clients[a->slot].frame; pointer_to(f.x+60,f.y+8); press(CIUKI_BUTTON_LEFT,1);
    pointer_to(f.x+90,f.y+30); pointer_to(f.x+110,f.y+50);
    next_size_w=200; next_size_h=150; assert(!desk_task_launch(&d,"calc",NULL)); struct fake_app *c=last_app;
    app_spawned(c); app_create_window(c); step("window created while another is dragged");
    pointer_to(f.x+130,f.y+60); press(CIUKI_BUTTON_LEFT,0); step("drag ends");
    app_paint(c,0,0,(unsigned)c->w,(unsigned)c->h,c->salt); step("its first frame");
    click(DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2,CIUKI_BUTTON_LEFT); assert(d.sh.levels); step("Start menu open");
    next_size_w=240; next_size_h=160; assert(!desk_task_launch(&d,"terminal",NULL)); struct fake_app *e=last_app;
    app_spawned(e); app_create_window(e); app_paint(e,0,0,(unsigned)e->w,(unsigned)e->h,e->salt); step("window created under the open menu");
    tap(DU_KEY_ESC); step("menu closed");
    wm_end();
}
static void row_hidden_create(unsigned m)
{
    row_name="hidden creation"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,60,60); step("visible foreground");
    int hidden=wm_v3_window_state(DESK_V3_OVERLAPPED,-1,100,90,160,100,2);
    assert(hidden>=0 && d.clients[hidden].minimized==2 && d.focus==a->slot);
    assert(!desk_task_visible(&d.clients[hidden])); step("created atomically hidden");
    turn(2000000000ull); assert(d.focus==a->slot); step("delay without focus change");
    wm_v3_activate(hidden,1);
    assert(d.clients[hidden].minimized==2 && d.focus==a->slot);
    step("activation does not show hidden window");
    key(0x38,1); tap(DU_KEY_TAB);
    for (int k=0;k<d.sh.switch_count;k++) assert(d.sh.switch_list[k]!=hidden);
    tap(DU_KEY_ESC); key(0x38,0); step("Alt+Tab excludes hidden window");
    wm_v3_place_at(hidden,100,90,160,100,0);
    assert(!d.clients[hidden].minimized && d.focus==a->slot && desk_task_visible(&d.clients[hidden]));
    step("show without activation");
    wm_v3_activate(hidden,1); assert(d.focus==hidden); step("shown window activated");
    wm_v3_close(hidden); assert(d.focus==a->slot); step("foreground restored after close");
    int minimized=wm_v3_window_state(DESK_V3_OVERLAPPED,-1,100,90,160,100,1);
    assert(minimized>=0 && d.clients[minimized].minimized==1 && d.focus==a->slot);
    assert(desk_task_visible(&d.clients[minimized])); step("initially minimized window");
    wm_end();
}
static void row_stretched(unsigned m)
{
    /* Maximise before the client re-lays out: the old backing is stretched
     * over the well; its updates must repaint every stretched texel. */
    row_name="stretched damage"; wm_begin(m,1);
    struct fake_app *a=app_open("files",220,140,60,60); step("window");
    desk_zoom(&d,a->slot); assert(d.clients[a->slot].zoomed); step("maximised, backing stretched");
    for (unsigned k=0;k<12;k++) turn(16666667ull);
    app_paint(a,0,0,30,20,0x515151u); step("client update while stretched (top-left)");
    app_paint(a,100,60,120,80,0x343434u); step("client update while stretched (bottom-right)");
    desk_zoom(&d,a->slot); step("restored");
    wm_end();
}
static void row_scroll_overlays(unsigned m)
{
    /* ScrollWindowEx while something is drawn above the window: the
     * minimise outline (DrawAnimatedRects) and the taskbar. A screen copy
     * must neither carry nor cover those pixels. */
    row_name="scroll under overlays"; wm_begin(m,1);
    struct fake_app *a=app_open("netsurf",260,200,200,100); app_fill(a,desk_theme->face); step("a window with a plain (erased) page");
    struct fake_app *b=app_open("files",514,276,40,60); step("a wide window above it");
    struct desk_box min=desk_min_box(&d.clients[b->slot]); click(min.x+2,min.y+2,CIUKI_BUTTON_LEFT);
    assert(d.clients[b->slot].minimized && d.animation.active); step("minimise outline starts");
    for (unsigned k=0;k<8;k++) {
        /* The outline sweeps over the plain page: the outline's own damage
         * lies in the page, and a translation of plain pixels "matches" the
         * screen everywhere but under the outline (scroll_plan). */
        turn(25000000ull);
        snprintf(row_step,sizeof(row_step),"%s: outline over a plain page, step %u",row_name,k); wm_frame(row_step);
    }
    for (unsigned k=0;k<4;k++) { app_scroll(a,k&1 ? -9 : 13,k*0x050505u); step("content scrolls"); }
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,100,180,300,260); assert(v>=0); step("v3 window reaching under the taskbar");
    for (unsigned k=0;k<4;k++) {
        uint32_t *p=(uint32_t *)d.clients[v].pixels; unsigned w=d.clients[v].info.width, h=d.clients[v].info.height;
        memmove(p,p+11*w,(size_t)(h-11)*w*4); for (unsigned q=(h-11)*w;q<h*w;q++) p[q]=(q*31u+k)&0xffffffu;
        any_damage(v,0,0,w,h); step("v3 window scrolls under the taskbar");
    }
    wm_end();
}
static void row_move(unsigned m)
{
    /* Moves: drag (coalesced), keyboard move, client DESK_MOVE, a window
     * taller than the work area dragged across the taskbar. */
    row_name="move"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,60,60); struct fake_app *b=app_open("ciuknote",240,160,200,140); step("two windows");
    struct desk_box f=d.clients[a->slot].frame; pointer_to(f.x+60,f.y+8); press(CIUKI_BUTTON_LEFT,1);
    for (unsigned k=0;k<6;k++) { pointer_to(d.mouse_x+17,d.mouse_y+9); if (k&1) step("dragged under the other window"); }
    press(CIUKI_BUTTON_LEFT,0); step("drop");
    desk_geometry_begin(&d,b->slot,0); for (unsigned k=0;k<4;k++) { tap(DU_KEY_LEFT); step("keyboard move"); } tap(DU_KEY_ENTER); step("keyboard move ends");
    struct ciuki_message msg; shell_message(&msg,DESK_MOVE,12); desk_put32(msg.data+4,10); desk_put32(msg.data+8,40); wm_send(a,&msg); step("client DESK_MOVE");
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,60,40,300,410); assert(v>=0); step("window taller than the work area");
    for (unsigned k=0;k<5;k++) { desk_move(&d,v,d.clients[v].frame.x+23,d.clients[v].frame.y); step("tall window moved across the taskbar"); }
    wm_end();
}
/* fx-26: a drag while other things repaint (a DOS window playing, the
 * dragged program's own update, the clock, a notification sliding in): the
 * window moves by BitBlt with the damaged parts cut out and repainted
 * (Windows 98 SetWindowPos without SWP_NOCOPYBITS), never a software
 * recomposition of both outer boxes per frame; every frame still equals a
 * full redraw. */
static void row_move_damaged(unsigned m)
{
    row_name="move with other damage"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,60,60), *b=app_open("ciuknote",240,160,420,300); step("two windows");
    struct desk_box f=d.clients[a->slot].frame; pointer_to(f.x+60,f.y+8); press(CIUKI_BUTTON_LEFT,1);
    uint64_t copies=d.stats.accel_copies, copied=d.stats.copy_bytes;
    for (unsigned k=0;k<12;k++) {
        app_paint(b,10,10,60,20,k);                       /* another window repaints every frame */
        if (k%4==1) app_paint(a,5,30,40,10,k);             /* the dragged program updates itself */
        if (k==5) { uint64_t previous=d.realtime_second; d.realtime_second++; desk_shell_clock_damage(&d,previous); }
        if (k==7) desk_shell_notify(&d,"Volume","Volume: 40%",DU_DLG_ICON_INFO,SH_NOTIFY_VOLUME);
        pointer_to(d.mouse_x+(k<6 ? 13 : -9),d.mouse_y+7);
        if (k==3) pointer_to(d.mouse_x+5,d.mouse_y+2);    /* two motions in one frame */
        step("dragged while other windows paint");
    }
    press(CIUKI_BUTTON_LEFT,0); step("drop");
    /* The move was copied (RAM; engine presenters also in scanout). */
    assert(d.stats.copy_bytes>copied);
    if (m==WM_ENGINE || m==WM_CACHE) assert(d.stats.accel_copies>copies);
    wm_end();
}
static void row_show_hide(unsigned m)
{
    /* ShowWindow: SW_HIDE exposes, SW_SHOW/activation paints, also when the
     * shown window was already the highest in the stacking. */
    row_name="show/hide"; wm_begin(m,1);
    struct fake_app *a=app_open("files",320,220,40,50); (void)a;
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,120,90,260,170); assert(v>=0); step("v3 window over a native one");
    struct desk_box f=d.clients[v].frame;
    wm_v3_place_at(v,f.x,f.y,d.clients[v].info.width,d.clients[v].info.height,2); assert(d.clients[v].minimized==2); step("SW_HIDE");
    wm_v3_activate(v,1); assert(d.clients[v].minimized==2); step("activation keeps hidden window hidden");
    wm_v3_place_at(v,f.x,f.y,d.clients[v].info.width,d.clients[v].info.height,0);
    wm_v3_activate(v,1); assert(!d.clients[v].minimized); step("SW_SHOW then activation");
    wm_v3_place_at(v,f.x,f.y,d.clients[v].info.width,d.clients[v].info.height,1); step("SW_MINIMIZE");
    wm_v3_activate(v,1); step("restored by activation");
    wm_v3_place_at(v,f.x+40,f.y+20,d.clients[v].info.width,d.clients[v].info.height,0); step("SetWindowPos move");
    int palette=wm_v3_window(DESK_V3_TOOL|DESK_V3_TOPMOST,-1,360,200,160,100); assert(palette>=0); step("topmost tool palette");
    struct desk_box fa=d.clients[a->slot].frame; click(fa.x+fa.w/2,fa.y+8,CIUKI_BUTTON_LEFT); assert(d.focus==a->slot); step("a normal window activated under it");
    struct desk_box pf=d.clients[palette].frame;
    wm_v3_place_at(palette,pf.x,pf.y,d.clients[palette].info.width,d.clients[palette].info.height,2); step("palette hidden (SW_HIDE)");
    wm_v3_place_at(palette,pf.x,pf.y,d.clients[palette].info.width,d.clients[palette].info.height,0);
    wm_v3_activate(palette,1); assert(!d.clients[palette].minimized && d.focus==palette); step("palette explicitly shown and activated, still the highest window");
    int popup=wm_v3_window(DESK_V3_POPUP|DESK_V3_TOPMOST,v,f.x+30,f.y+60,120,80); assert(popup>=0); step("owned popup (menu)");
    wm_v3_close(popup); step("popup destroyed: saved bits restored by repaint");
    wm_end();
}
static void row_minimize(unsigned m)
{
    row_name="minimise/restore"; wm_begin(m,1);
    struct fake_app *a=app_open("files",320,220,40,50); struct fake_app *b=app_open("calc",200,140,200,120); (void)a;
    struct desk_box min=desk_min_box(&d.clients[b->slot]); click(min.x+2,min.y+2,CIUKI_BUTTON_LEFT); step("minimised");
    for (unsigned k=0;k<8;k++) { turn(25000000ull); wm_frame("minimise outline"); }
    struct desk_box t=desk_task_button(&d,b->slot); click(t.x+5,t.y+5,CIUKI_BUTTON_LEFT); assert(!d.clients[b->slot].minimized); step("restored from its task button");
    for (unsigned k=0;k<8;k++) { turn(25000000ull); wm_frame("restore outline"); }
    struct desk_box z=desk_shade_box(&d.clients[b->slot]); click(z.x+2,z.y+2,CIUKI_BUTTON_LEFT); step("maximised");
    for (unsigned k=0;k<8;k++) { turn(25000000ull); wm_frame("zoom outline"); }
    desk_collapse(&d,a->slot); step("shaded"); desk_collapse(&d,a->slot); step("unshaded");
    wm_end();
}
static void row_close(unsigned m)
{
    /* WM_CLOSE: the caption and task button say "Closing..." while the
     * program decides; a declined close restores both; DESK_CLOSE exposes. */
    row_name="close"; wm_begin(m,1);
    struct fake_app *a=app_open("files",320,220,40,50); struct fake_app *b=app_open("ciuknote",260,170,140,110);
    key(0x38,1); tap(DU_KEY_F4); key(0x38,0); assert(d.clients[b->slot].closing); step("Alt+F4: Closing...");
    app_close_ack(b,0); assert(!d.clients[b->slot].closing); step("the program declined the close");
    struct desk_box x=desk_close_box(&d.clients[b->slot]); click(x.x+2,x.y+2,CIUKI_BUTTON_LEFT); step("close button");
    app_close(b); step("window destroyed, the one beneath exposed");
    app_close(a); step("last window destroyed");
    wm_end();
}
static void row_death(unsigned m)
{
    row_name="process death"; wm_begin(m,1);
    struct fake_app *a=app_open("files",320,220,40,50); struct fake_app *b=app_open("calc",200,140,150,100); (void)a;
    app_exit(b); step("a program crashed (reaped)");
    int owner=wm_v3_window(DESK_V3_OVERLAPPED,-1,200,120,260,170); int owned=wm_v3_window(DESK_V3_OVERLAPPED,owner,260,180,180,110);
    assert(owner>=0 && owned>=0); step("Win32 owner and owned window");
    desk_drop_client(&d,v3_root); step("the Win32 server's channel broke");
    wm_end();
}
static void row_activation(unsigned m)
{
    /* WM_ACTIVATE/WM_SETFOCUS/WM_KILLFOCUS: captions, task buttons, the
     * caret and focus ring of the Run dialog, the desktop icon outline. */
    row_name="activation"; wm_begin(m,1);
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN); assert(run>=0); step("Run dialog focused (caret)");
    struct fake_app *a=app_open("files",300,200,200,150); assert(d.focus==a->slot); step("a program window takes the focus");
    struct desk_box c=d.clients[run].frame; click(c.x+c.w/2,c.y+8,CIUKI_BUTTON_LEFT); assert(d.focus==run); step("Run dialog clicked");
    key(0x38,1); tap(DU_KEY_TAB); key(0x38,0); step("Alt+Tab");
    key(0x38,1); tap(DU_KEY_ESC); key(0x38,0); step("Alt+Esc");
    click(600,300,CIUKI_BUTTON_LEFT); step("desktop clicked: no active window");
    wm_end();
}
static void row_caption(unsigned m)
{
    row_name="caption"; wm_begin(m,1);
    struct fake_app *a=app_open("files",320,220,40,50); struct fake_app *b=app_open("calc",200,140,260,160); (void)b;
    app_title(a,"Files - Documents"); step("WM_SETTEXT");
    a->hung=1; turn(1100000000ull); turn(5100000000ull); assert(d.clients[a->slot].unresponsive); step("Not responding");
    a->hung=0; app_answer_pings(); step("responding again");
    struct desk_box x=desk_close_box(&d.clients[b->slot]); pointer_to(x.x+2,x.y+2); step("title button hot");
    press(CIUKI_BUTTON_LEFT,1); step("title button pressed"); pointer_to(300,300); press(CIUKI_BUTTON_LEFT,0); step("released elsewhere");
    /* G15 WS_EX_CONTEXTHELP: the "?" takes the minimise slot (a style change repaints the caption),
     * is hot and pressed like any title button, and HELP goes to the client. */
    int h=wm_v3_window(DESK_V3_OVERLAPPED|DESK_V3_CONTEXTHELP,-1,120,110,240,150);
    if (h>=0) {
        step("window with the ? caption button");
        struct desk_box hb=desk_help_box(&d.clients[h]); assert(hb.w>0 && !desk_min_box(&d.clients[h]).w);
        pointer_to(hb.x+hb.w/2,hb.y+hb.h/2); step("? button hot");
        press(CIUKI_BUTTON_LEFT,1); step("? button pressed (HELP sent)"); pointer_to(300,300); press(CIUKI_BUTTON_LEFT,0); step("released elsewhere");
        wm_v3_style(h,DESK_V3_OVERLAPPED); assert(!desk_help_box(&d.clients[h]).w); step("style without ?: minimise and zoom again");
        wm_v3_style(h,DESK_V3_OVERLAPPED|DESK_V3_CONTEXTHELP); step("style with ? again");
    }
    wm_end();
}
static void row_menus(unsigned m)
{
    row_name="menus"; wm_begin(m,1);
    struct fake_app *a=app_open("files",320,220,40,50); (void)a;
    click(DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2,CIUKI_BUTTON_LEFT); step("Start menu");
    struct sh_menu *menu=&d.sh.menus[0];
    for (int k=0;k<menu->count;k++) if (menu->items[k].action==SH_ACT_SUBMENU) {
        int y=menu->box.y+3; for (int j=0;j<k;j++) y+=menu->items[j].flags&SH_ITEM_SEPARATOR ? SH_SEPARATOR : menu->row_h;
        pointer_to(menu->box.x+40,y+4); step("submenu opened by hover"); break;
    }
    tap(DU_KEY_DOWN); step("menu key down"); tap(DU_KEY_RIGHT); step("menu key right"); tap(DU_KEY_LEFT); step("menu key left");
    tap(DU_KEY_ESC); tap(DU_KEY_ESC); step("menus closed");
    click(560,300,CIUKI_BUTTON_RIGHT); step("desktop context menu"); click(560,10+DESK_TOPBAR,CIUKI_BUTTON_LEFT); step("dismissed");
    struct desk_box t=desk_task_button(&d,a->slot); click(t.x+4,t.y+4,CIUKI_BUTTON_RIGHT); step("task button menu"); tap(DU_KEY_ESC); step("dismissed");
    wm_end();
}
static void row_tooltip(unsigned m)
{
    row_name="tooltip"; wm_begin(m,1);
    (void)app_open("files",320,220,40,50); (void)app_open("calc",200,140,300,60); (void)app_open("ciuknote",220,140,200,200);
    struct fake_app *a=app_open("terminal",220,140,120,250);
    struct desk_box t=desk_task_button(&d,a->slot); pointer_to(t.x+t.w/2,t.y+t.h/2); step("hover the last task button");
    turn(700000000ull); assert(d.sh.tooltip); step("tooltip shown");
    struct fake_app *b=app_open("tasks",200,140,260,160); (void)b; wm_frame("tooltip: task buttons re-laid out (same turn)");
    turn(16666667ull); step("tooltip re-anchored");
    pointer_to(300,300); step("tooltip hidden");
    wm_end();
}
static void row_popups(unsigned m)
{
    row_name="tray popups"; wm_begin(m,1);
    struct fake_app *a=app_open("files",400,260,200,40); (void)a;
    struct desk_box v=desk_shell_tray_icon_box(&d,SH_TRAY_VOLUME); click(v.x+4,v.y+4,CIUKI_BUTTON_LEFT); assert(d.sh.volume_open); step("volume popup");
    tap(DU_KEY_UP); step("volume changed");
    turn(100000000ull); click(v.x+4,v.y+4,CIUKI_BUTTON_LEFT);
    assert(!d.sh.volume_open && last_app && !strcmp(d.clients[last_app->slot].application,"mixer"));
    step("G22 volume double-click closes popup and launches mixer");
    turn(1000000000ull); click(v.x+4,v.y+4,CIUKI_BUTTON_LEFT);
    assert(d.sh.volume_open); step("G22 isolated volume click keeps popup");
    tap(DU_KEY_ESC); step("volume popup closed");
    desk_shell_notify(&d,"Network","Cable connected",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS); step("notification");
    for (unsigned k=0;k<12;k++) { turn(16666667ull); wm_frame("notification slides in"); }
    turn(8100000000ull); step("notification expired");
    wm_end();
}
static void row_resources(unsigned m)
{
    /* G30: the Resource Meter tray icon: appears and disappears (the clock and every icon move), changes level, tooltip, click. */
    row_name="resource meter tray icon"; wm_begin(m,1);
    struct fake_app *meter=app_open("resmeter",300,160,200,100); (void)meter;
    struct fake_app *other=app_open("files",320,200,60,150); (void)other;
    struct sh_resources r={.visible=1,.system=80,.user=80,.gdi=95,.level=0};
    desk_shell_resources_update(&d,&r); step("Resource Meter icon appears: the tray widens");
    r.system=25; r.user=25; r.level=1; desk_shell_resources_update(&d,&r); step("level low: the bar changes");
    struct desk_box i=desk_shell_tray_icon_box(&d,SH_TRAY_RESOURCES); assert(i.w==SH_TRAY_ICON_SIZE);
    const struct desk_theme *base_theme=desk_theme;
    pointer_to(i.x+4,i.y+4); step("hover the icon");
    turn(700000000ull); assert(d.sh.tooltip==7);
    assert(desk_theme==base_theme); /* tooltip measurement must restore its temporary role */
    step("tooltip with the three values");
    r.system=10; r.level=2; desk_shell_resources_update(&d,&r); step("critical while the tooltip shows");
    click(i.x+4,i.y+4,CIUKI_BUTTON_LEFT); step("click raises the Resource Meter window");
    r.visible=0; desk_shell_resources_update(&d,&r); assert(!d.sh.tooltip || d.sh.tooltip!=7); step("Resource Meter closed: the icon is removed");
    struct desk_box gone=desk_shell_tray_icon_box(&d,SH_TRAY_RESOURCES); assert(!gone.w);
    wm_end();
}
static void row_switcher(unsigned m)
{
    row_name="switcher"; wm_begin(m,1);
    (void)app_open("files",300,200,40,50); (void)app_open("calc",200,140,260,160); (void)app_open("ciuknote",260,170,120,220);
    key(0x38,1); tap(DU_KEY_TAB); step("Alt+Tab switcher"); tap(DU_KEY_TAB); step("next"); key(0x38,0); step("switched");
    wm_end();
}
static void row_internal(unsigned m)
{
    row_name="built-in windows"; wm_begin(m,1);
    int about=desk_internal_open(&d,DESK_INTERNAL_ABOUT); assert(about>=0); step("About");
    struct desk_box c=desk_content(&d.clients[about]); click(c.x+8+80,c.y+12,CIUKI_BUTTON_LEFT); step("About > System");
    struct fake_app *a=app_open("files",280,140,340,290); step("a window opens: About counts it");
    app_close(a); step("a window closes");
    desk_shell_message(&d,"Programs","A message.",1); step("message box");
    desk_shell_message(&d,"Programs","A second message replaces the first.",0); step("message replaced");
    wm_end();
}
static void row_fault(unsigned m)
{
    /* G13: the native program fault dialog is a message window with a Details panel. */
    row_name="native fault dialog"; wm_begin(m,1);
    struct ciuki_w32_fault f={.kind=W32_REPORT_NATIVE_FAULT,.pid=42,.tid=43,.code=14u|6u<<8,.eip=0x401234,.offset=0x10,.valid=3};
    strcpy(f.exe,"crasher"); f.stack[0]=0xdeadbeef; f.stack[1]=0x01020304;
    desk_w32_fault_dialog(&d,&f); step("illegal operation dialog");
    tap(DU_KEY_TAB); step("Details panel opens");
    tap(DU_KEY_TAB); step("Details panel closes");
    tap(DU_KEY_ENTER); step("Close");
    wm_end();
}
static unsigned icon_ink_count(struct desk_box b,uint32_t ink)
{
    unsigned count=0;
    for (int y=b.y;y<b.y+b.h && y<(int)d.height;y++)
        for (int x=b.x;x<b.x+b.w && x<(int)d.width;x++)
            if (x>=0 && y>=0) count+=(d.pixels[(unsigned)y*d.width+(unsigned)x]&0xffffffu)==(ink&0xffffffu);
    return count;
}
static void row_icons(unsigned m)
{
    row_name="desktop icons"; wm_begin(m,1);
    link_variant=1; d.v3_links_next=0; turn(16666667ull); step("a shortcut appears on the desktop");
    struct desk_box icon=d.sh.icons[0].box; click(icon.x+icon.w/2,icon.y+20,CIUKI_BUTTON_LEFT); step("icon selected");
    link_variant=2; d.v3_links_next=0; turn(16666667ull); step("shortcuts change while an icon is selected");
    link_variant=3; d.v3_links_next=0; turn(16666667ull); step("shortcuts removed");
    wm_end();
    wm_begin(m,1); g19_drop_fixture=1; d.sh.folder->command=DF_REFRESH; desk_folder_service(&d);
    step("compressed desktop fixture loaded"); assert(d.sh.folder->model.count==1);
    d.sh.folder->model.entries[0].meta.attributes|=CIUKI_ATTR_COMPRESSED;
    desk_folder_changed(&d); desk_shell_state_read(&d,DESK_SHELLSTATE_KNOWN);
    step("compressed desktop file uses alternate colour");
    struct desk_box label=d.sh.icons[3].box;
    uint32_t ink=du_tint_ink(DU_TINT_COMPRESSED,desk_theme->desktop);
    unsigned coloured=icon_ink_count(label,ink); assert(coloured>3);
    desk_shell_state_read(&d,DESK_SHELLSTATE_KNOWN|DESK_SHELLSTATE_PLAIN_NTFS);
    step("ShowCompColor off repaints desktop labels");
    assert(icon_ink_count(label,ink)<coloured);
    desk_shell_state_read(&d,DESK_SHELLSTATE_KNOWN);
    step("ShowCompColor on repaints desktop labels");
    assert(icon_ink_count(label,ink)==coloured);
    wm_end(); g19_drop_fixture=0;
}
static void row_fullscreen(unsigned m)
{
    /* A DOS game full screen: the display returns (display_poll, RESYNC). */
    row_name="full-screen return"; wm_begin(m,1);
    (void)app_open("dosbox",320,200,60,60); step("DOS window");
    for (size_t k=0;k<(size_t)d.width*d.height;k++) scanout[k]=(uint32_t)(k*2654435761u);
    desk_accel_reset(&d,55); struct ciuki_input_event e={.type=CIUKI_INPUT_RESYNC,.monotonic_ns=d.now_ns}; desk_input(&d,&e);
    step("display returned: everything repainted");
    wm_end();
}
static void row_gfx(unsigned m)
{
    row_name="graphics presenter"; wm_begin(m,1);
    struct fake_app *a=app_open("gfxdemo",320,240,60,60);
    for (unsigned k=0;k<6;k++) { app_gfx(a); step("scaled scene frame"); }
    desk_zoom(&d,a->slot); step("maximised"); app_gfx(a); step("frame while stretched");
    wm_end();
}
static void row_topbar(unsigned m)
{
    /* Win32 tool windows and popups may cover the top bar (it is drawn under
     * the windows); their updates there must reach the screen. */
    row_name="top bar overlap"; wm_begin(m,1);
    int v=wm_v3_window(DESK_V3_TOOL,-1,300,4,240,80); assert(v>=0); step("tool window over the top bar");
    for (unsigned k=0;k<3;k++) { fill_pattern(v,k*0x0a0a0au); any_damage(v,0,0,d.clients[v].info.width,d.clients[v].info.height); step("tool window updates"); }
    int p=wm_v3_window(DESK_V3_POPUP,-1,40,2,160,60); assert(p>=0); fill_pattern(p,0x404040u); any_damage(p,0,0,160,60); step("popup over the top bar");
    wm_end();
}
static void row_theme(unsigned m)
{
    row_name="theme"; wm_begin(m,1);
    (void)app_open("files",300,200,40,50);
    for (unsigned k=0;k<CFG_THEMES;k++) { desk_theme_use(cfg_theme_names[k]); desk_theme_changed(&d); step("theme changed"); }
    wm_end();
}
static void row_strips(unsigned m)
{
    /* An exposure repaints any strip; the result must equal a whole repaint
     * (text with negative bearings, ascenders above the capital line). */
    row_name="exposure strips"; wm_begin(m,1);
    (void)desk_internal_open(&d,DESK_INTERNAL_ABOUT); (void)app_open("files",300,200,330,200);
    desk_shell_notify(&d,"Notice","Typography: jumping quickly, glyphs dip below",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
    click(DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2,CIUKI_BUTTON_LEFT); step("scene");
    uint32_t *full=calloc((size_t)d.width*d.height,4), *parts=calloc((size_t)d.width*d.height,4);
    struct desktop *o=malloc(sizeof(d)); assert(full && parts && o);
    *o=d; o->hw_cursor=1; o->pixels=full; desk_composite(o,(struct desk_box){0,0,(int)d.width,(int)d.height});
    for (int width=1;width<=5;width+=2) for (int x0=0;x0<width;x0++) {
        memcpy(parts,full,(size_t)d.width*d.height*4);
        for (int x=x0;x<(int)d.width;x+=width*2) for (int y=0;y<(int)d.height;y++) for (int k=0;k<width && x+k<(int)d.width;k++) parts[(size_t)y*d.width+x+k]=0xff00ffu;
        *o=d; o->hw_cursor=1; o->pixels=parts;
        for (int x=x0;x<(int)d.width;x+=width*2) desk_composite(o,(struct desk_box){x,0,width,(int)d.height});
        for (size_t k=0;k<(size_t)d.width*d.height;k++) if (parts[k]!=full[k]) {
            fprintf(stderr,"%s %s: strip width %d repaints pixel %zu,%zu as %06x, a whole repaint gives %06x\n",
                    wm_names[wm_mode],row_name,width,k%d.width,k/d.width,parts[k],full[k]);
            abort();
        }
        *o=d; o->hw_cursor=1; o->pixels=parts; memcpy(parts,full,(size_t)d.width*d.height*4);
        for (int y=x0;y<(int)d.height;y+=width*2) for (int x=0;x<(int)d.width;x++) for (int k=0;k<width && y+k<(int)d.height;k++) parts[(size_t)(y+k)*d.width+x]=0xff00ffu;
        for (int y=x0;y<(int)d.height;y+=width*2) desk_composite(o,(struct desk_box){0,y,(int)d.width,width});
        for (size_t k=0;k<(size_t)d.width*d.height;k++) if (parts[k]!=full[k]) {
            fprintf(stderr,"%s %s: band height %d repaints pixel %zu,%zu as %06x, a whole repaint gives %06x\n",
                    wm_names[wm_mode],row_name,width,k%d.width,k/d.width,parts[k],full[k]);
            abort();
        }
    }
    free(full); free(parts); free(o);
    wm_end();
}
static int fake_lease(struct desktop *dd, uint32_t pid, int acquire, uint32_t w, uint32_t h, uint32_t bpp, uint32_t generation)
{
    (void)pid; (void)bpp;
    if (acquire) dd->v3_lease_tuple=(struct desk_lease_tuple){.token=7,.generation=generation,.mode=0x101,.scale=1,
        .surface={w,h,w,w*h,1},.native_width=640,.native_height=480,.native_bpp=32};
    return 0;
}
static void row_lease(unsigned m)
{
    /* A Win32 DirectDraw program owns the display (f5-08 lease); when it
     * ends or loses activation the whole desktop is repainted. */
    if (m!=WM_SOFTWARE) return; /* the lease resets the engine generation, which the engine models pin */
    row_name="display lease"; wm_begin(m,1); d.v3_lease=fake_lease;
    (void)app_open("files",300,200,40,50);
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,200,120,240,160); assert(v>=0 && d.focus==v); step("Win32 window");
    struct desk_client *c=&d.clients[v]; struct ciuki_message msg; v3msg(&msg,DESK_V3_LEASE,16,c->v3_id,c->v3_generation);
    desk_put32(msg.data+16,1); desk_put32(msg.data+20,320); desk_put32(msg.data+24,200); desk_put32(msg.data+28,8);
    assert(!desk_v3_receive(&d,v3_root,&msg) && d.v3_lease_state==1);
    for (size_t k=0;k<(size_t)d.width*d.height;k++) scanout[k]=(uint32_t)(k*40503u);
    assert(!desk_redraw(&d)); /* composition waits while leased */
    v3msg(&msg,DESK_V3_LEASE,16,c->v3_id,c->v3_generation);
    assert(!desk_v3_receive(&d,v3_root,&msg) && !d.v3_lease_state); step("lease released: desktop repainted");
    wm_end();
}
static void row_selection(unsigned m)
{
    /* fx-19 selection: click, Ctrl and Shift clicks, the rubber band (and a
     * band ended by an icon rebuild: the merge failure of fx-15b), keyboard
     * selection; each changes icon looks and the focus outline. */
    row_name="selection"; wm_begin(m,1);
    (void)app_open("files",280,180,330,60);
    link_variant=2; d.v3_links_next=0; turn(16666667ull); step("two shortcuts on the desktop");
    int x,y; icon_point(0,&x,&y); click(x,y,CIUKI_BUTTON_LEFT); step("click selects");
    turn(600000000ull); icon_point(1,&x,&y); key(0x1d,1); click(x,y,CIUKI_BUTTON_LEFT); key(0x1d,0); step("Ctrl+click adds");
    turn(600000000ull); icon_point(3,&x,&y); key(0x2a,1); click(x,y,CIUKI_BUTTON_LEFT); key(0x2a,0); step("Shift+click selects the range");
    pointer_to(150,300); press(CIUKI_BUTTON_LEFT,1); step("band starts");
    pointer_to(60,200); step("band grows"); pointer_to(20,90); step("band covers icons");
    press(CIUKI_BUTTON_LEFT,0); step("band ends");
    pointer_to(160,320); press(CIUKI_BUTTON_LEFT,1); pointer_to(40,150); step("second band");
    link_variant=3; d.v3_links_next=0; turn(16666667ull); step("icons rebuilt during the band: the band ends");
    press(CIUKI_BUTTON_LEFT,0); step("release");
    click(200,400,CIUKI_BUTTON_LEFT); key(0x1d,1); tap(0x1e); key(0x1d,0); step("Ctrl+A");
    tap(DU_KEY_DOWN); step("arrow"); key(0x2a,1); tap(DU_KEY_DOWN); key(0x2a,0); step("Shift+arrow");
    key(0x1d,1); tap(DU_KEY_UP); tap(DU_KEY_SPACE); key(0x1d,0); step("Ctrl+arrow, Ctrl+Space");
    wm_end();
}
static void row_drag(unsigned m)
{
    /* fx-19 drag and drop: the drag image follows the pointer over windows,
     * the taskbar and the desktop; the drop target is highlighted; hovering a
     * task button restores its window; Esc and the right-drag menu end it. */
    row_name="drag and drop"; wm_begin(m,1);
    struct fake_app *files=app_open("files",280,180,330,50);
    struct fake_app *note=app_open("ciuknote",240,150,330,270); app_accept_files(note,1);
    struct fake_app *calc=app_open("calc",200,120,150,200);
    struct desk_box min=desk_min_box(&d.clients[calc->slot]); click(min.x+2,min.y+2,CIUKI_BUTTON_LEFT);
    for (unsigned k=0;k<8;k++) turn(25000000ull);
    step("three windows, one minimised");
    int x,y; icon_point(0,&x,&y); pointer_to(x,y); press(CIUKI_BUTTON_LEFT,1);
    pointer_to(x+12,y+9); step("icon drag starts: drag image");
    pointer_to(400,120); step("image over a window");
    struct desk_box t=desk_task_button(&d,calc->slot); pointer_to(t.x+6,t.y+6); step("image over a task button");
    turn(1100000000ull); step("hover restores the minimised window");
    pointer_to(220,330); step("image over the desktop");
    tap(DU_KEY_ESC); step("Esc cancels");
    press(CIUKI_BUTTON_LEFT,0); step("release after cancel");
    icon_point(1,&x,&y); pointer_to(x,y); press(CIUKI_BUTTON_RIGHT,1); pointer_to(x+40,y+60); pointer_to(600,430); step("right drag");
    press(CIUKI_BUTTON_RIGHT,0); assert(d.sh.dnd.menu); step("right-drag menu"); tap(DU_KEY_ESC); step("menu cancelled");
    icon_point(1,&x,&y); pointer_to(x,y); press(CIUKI_BUTTON_LEFT,1); pointer_to(x+50,y+30); pointer_to(200,300); step("reposition drag");
    press(CIUKI_BUTTON_LEFT,0); step("icon dropped at a new place");
    assert(files_drag_begin(files,1)); step("Files drags two items");
    icon_point(2,&x,&y); pointer_to(x,y); step("over the Trash: target highlighted");
    pointer_to(200,300); step("over the desktop: highlight removed");
    struct desk_box nb=desk_content(&d.clients[note->slot]); pointer_to(nb.x+30,nb.y+30); step("over a WM_DROPFILES window");
    press(CIUKI_BUTTON_LEFT,0); step("dropped on the window (DROPFILES, no transfer)");
    assert(files_drag_begin(files,2)); pointer_to(200,10); step("right drag from Files over the top bar");
    tap(DU_KEY_ESC); press(CIUKI_BUTTON_RIGHT,0); step("cancelled");
    wm_end();
}
#include "g18_shortcut_test.h"
#include "g18_tray_test.h"
static void row_startup(unsigned m)
{
    row_name="startup programs"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,180,80,100); step("startup program shows a window");
    struct fake_app *b=app_open("ciuknote",350,240,210,160); step("next startup program activates");
    app_close(b); step("startup program closes and exposes previous window");
    app_close(a); step("startup batch windows closed");
    wm_end();
}
static int saver_monitor_error;
static unsigned saver_monitor_calls;
static int saver_monitor(int state)
{
    assert(state==-1 || state==1 || state==2);
    saver_monitor_calls++; return saver_monitor_error;
}
static struct ciuki_screen_control saver_shared;
static int saver_control(struct ciuki_screen_control *q)
{
    assert(q->version==CIUKI_SCREEN_VERSION && q->size==sizeof(*q));
    if (q->action==CIUKI_SCREEN_CONFIG) {
        saver_shared=*q; saver_shared.sequence++;
    } else if (q->action==CIUKI_SCREEN_STATUS) {
        saver_shared.running=(unsigned)q->value;
        if (q->sequence==saver_shared.sequence) saver_shared.flags=saver_shared.command=0;
    } else assert(!q->action);
    *q=saver_shared; return 0;
}
static void row_saver(unsigned m)
{
    row_name="G10 saver"; wm_begin(m,1);
    (void)app_open("ciuknote",240,160,100,100); step("application before saver");
    uint32_t *portrait=malloc(256*256*4); assert(portrait);
    for (unsigned i=0;i<256*256;i++) portrait[i]=i*31u&0xffffffu;
    d.portrait=portrait;
    assert(desk_saver_start(&d,3)==-EINVAL);
    for (unsigned k=0;k<3;k++) {
        assert(!desk_saver_start(&d,k)); step("preview start");
        for (unsigned frame=0;frame<3;frame++) { turn(50000000ull); wm_frame("animated saver"); }
        unsigned sent=fake_sent;
        struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};
        desk_input(&d,&e); assert(!d.saver_active); step("input dismisses and restores desktop");
        for (unsigned n=sent;n<fake_sent;n++) assert(fake_messages[n].data[1]!=DESK_BUTTON);
    }
    d.sh.cfg.saver_enabled=1; d.sh.cfg.saver_seconds=1;
    d.now_ns=wm_clock; d.saver_idle=d.now_ns; turn(999000000ull); assert(!d.saver_active);
    turn(1000000ull); assert(d.saver_active); wm_frame("idle activation");
    tap(DU_KEY_ESC); step("keyboard dismisses");
    d.v3_lease_state=1; d.saver_idle=d.now_ns-2000000000ull;
    desk_saver_tick(&d); assert(!d.saver_active); assert(desk_saver_start(&d,0)==-EBUSY);
    d.v3_lease_state=0; d.sh.cfg.saver_enabled=0;
    d.monitor_power=saver_monitor; saver_monitor_error=0; saver_monitor_calls=0;
    d.sh.cfg.monitor_seconds=1; d.saver_idle=d.now_ns-2000000000ull;
    desk_saver_tick(&d); assert(d.monitor_off && saver_monitor_calls==1);
    uint64_t before_present=d.presents;
    desk_damage_add(&d.damage,(struct desk_box){0,0,640,480},640,480);
    assert(!desk_redraw(&d) && d.presents==before_present && d.damage.count);

    saver_monitor_error=-EIO;
    struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=1};
    desk_input(&d,&motion); assert(d.monitor_off);
    saver_monitor_error=0; desk_input(&d,&motion); assert(!d.monitor_off);
    step("monitor wake repaints scene");
    saver_monitor_error=-EOPNOTSUPP; d.saver_idle=d.now_ns-2000000000ull;
    desk_saver_tick(&d); assert(!d.monitor_off && d.monitor_failed);
    unsigned calls=saver_monitor_calls; desk_saver_tick(&d); assert(calls==saver_monitor_calls);
    /* fx-followups8 (m64true review R4): a driver busy for a moment (-EBUSY) is asked again after a back-off of
     * 1, 2, 4 and 8 seconds, the notice and the failed flag staying down; any other refusal is final. */
    saver_monitor_error=0; d.monitor_failed=0; d.monitor_retries=0; d.monitor_retry_ns=0;
    desk_input(&d,&motion); assert(!d.monitor_off);
    d.saver_idle=d.now_ns-2000000000ull; saver_monitor_error=-EBUSY; calls=saver_monitor_calls;
    desk_saver_tick(&d);
    assert(saver_monitor_calls==calls+1 && !d.monitor_off && !d.monitor_failed && d.monitor_retries==1 &&
           d.monitor_retry_ns==d.now_ns+1000000000ull);
    desk_saver_tick(&d); assert(saver_monitor_calls==calls+1);                     /* inside the back-off: no call */
    for (unsigned n=2;n<=DESK_MONITOR_RETRIES;n++) {
        d.now_ns=d.monitor_retry_ns; unsigned c=saver_monitor_calls;
        desk_saver_tick(&d);
        assert(saver_monitor_calls==c+1 && !d.monitor_failed && d.monitor_retries==n &&
               d.monitor_retry_ns==d.now_ns+(1000000000ull<<(n-1u)));
    }
    assert(d.monitor_retry_ns-d.now_ns==8000000000ull);
    d.now_ns=d.monitor_retry_ns; desk_saver_tick(&d);                              /* the retries are spent */
    assert(!d.monitor_off && d.monitor_failed);
    desk_input(&d,&motion); assert(!d.monitor_failed && !d.monitor_retries && !d.monitor_retry_ns);
    d.saver_idle=d.now_ns-2000000000ull; saver_monitor_error=-EBUSY; desk_saver_tick(&d);
    assert(d.monitor_retries==1 && !d.monitor_off);
    saver_monitor_error=0; d.now_ns=d.monitor_retry_ns; calls=saver_monitor_calls;     /* the driver is idle again */
    desk_saver_tick(&d); assert(d.monitor_off && !d.monitor_failed && !d.monitor_retries && !d.monitor_retry_ns);
    desk_input(&d,&motion); assert(!d.monitor_off);
    d.saver_idle=d.now_ns-2000000000ull; saver_monitor_error=-EBUSY; desk_saver_tick(&d);
    assert(d.monitor_retries==1);
    saver_monitor_error=-EOPNOTSUPP; d.now_ns=d.monitor_retry_ns; desk_saver_tick(&d);
    assert(d.monitor_failed && !d.monitor_off);                                    /* another error is final */
    desk_input(&d,&motion); d.monitor_failed=0;
    puts("PASS fx-followups8 monitor power-off retry: back-off 1, 2, 4, 8 s on -EBUSY, final on other errors");
    d.sh.cfg.monitor_seconds=0;
    d.screen_control=saver_control; memset(&saver_shared,0,sizeof(saver_shared));
    desk_saver_config(&d); assert(saver_shared.timeout==1 && !saver_shared.enabled);
    saver_shared.enabled=1; saver_shared.timeout=120;
    saver_shared.command=0xf140; saver_shared.argument=2;
    saver_shared.flags=CIUKI_SCREEN_PERSIST; saver_shared.sequence++;
    d.saver_poll=0; desk_saver_tick(&d);
    assert(d.saver_active && d.saver_kind==2 && d.sh.want_save);
    assert(!saver_shared.flags && !saver_shared.command);
    step("shared SC_SCREENSAVE request");
    desk_input(&d,&motion); desk_saver_tick(&d); assert(!saver_shared.running);
    saver_shared.running=1; d.saver_poll=0; desk_saver_tick(&d);
    assert(d.saver_external_running && desk_saver_start(&d,0)==-EBUSY);
    saver_shared.running=0; d.saver_poll=0; desk_saver_tick(&d);
    assert(!d.saver_external_running);
    saver_shared.inhibited=1; d.saver_poll=0; desk_saver_tick(&d);
    assert(d.saver_display_inhibited && desk_saver_start(&d,0)==-EBUSY);
    saver_shared.inhibited=0; d.saver_poll=0; desk_saver_tick(&d);
    assert(!d.saver_display_inhibited);
    d.sh.cfg.saver_enabled=0; d.screen_control=NULL;
    d.portrait=NULL; free(portrait);
    wm_end();
}
static void row_find(unsigned m)
{
    row_name="Find entry points"; wm_begin(m,1);
    /* Start > Find menu damage, F3 on the desktop, Win+F without a stray
     * Start toggle on release. Real Files controls/results are exercised
     * against full client redraws in files_search_test.c. */
    unsigned launched=find_launches;
    tap(0x15b); step("Start menu opens with Find");
    struct sh_menu *menu=&d.sh.menus[0]; int find=-1;
    for (int i=0;i<menu->count;i++) if (menu->items[i].action==SH_ACT_SUBMENU && menu->items[i].arg==SH_MENU_FIND) find=i;
    assert(find>=0 && menu->items[find].mark==1);
    for (unsigned i=0; menu->hot!=find && i<SH_ITEMS; i++) tap(DU_KEY_DOWN);
    assert(menu->hot==find);
    tap(DU_KEY_RIGHT); step("Find submenu opens");
    assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_FIND && d.sh.menus[1].items[0].mark==1);
    tap(DU_KEY_ENTER); step("Find submenu launches Files"); assert(!d.sh.levels && find_launches==launched+1);
    launched=find_launches;
    d.focus=-1; tap(FM_FIND_KEY); step("F3 queues Files Find"); assert(find_launches==launched+1);
    tap(0x15b); step("Start open before Win+F");
    key(0x15b,1); tap(0x21); key(0x15b,0); step("Win+F launches and closes Start");
    assert(!d.sh.levels && find_launches==launched+2);
    key(0x15b,1); key(0x1d,1); tap(0x21); key(0x1d,0); key(0x15b,0);
    assert(find_launches==launched+2); step("Win+Ctrl+F is separate from file search");
    key(0x15b,1); tap(0x20); key(0x15b,0); tap(0x21);
    assert(find_launches==launched+2); step("released Windows key does not latch Find");
    key(0x15b,1); struct ciuki_input_event reset={.type=CIUKI_INPUT_RESYNC}; desk_input(&d,&reset); tap(0x21);
    assert(find_launches==launched+2); step("input reset clears Windows-key state");
    tap(0x15b); tap(0x21); step("Start Find by its access key");
    assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_FIND);
    tap(0x21); step("Files or Folders by its access key");
    assert(!d.sh.levels && find_launches==launched+3);
    wm_end();
}
static void disk_ui_present(struct du_ui *u,const char *label,void *ctx)
{
    struct fake_app *a=ctx; struct desk_client *c=&d.clients[a->slot];
    assert(c->info.width==(unsigned)u->canvas.width && c->info.height==(unsigned)u->canvas.height);
    memcpy((void *)c->pixels,u->canvas.pixels,(size_t)u->canvas.width*u->canvas.height*4);
    struct ciuki_message message; shell_message(&message,DESK_DAMAGE,24);
    desk_put32(message.data+4,0); desk_put32(message.data+8,0);
    desk_put32(message.data+12,(unsigned)u->canvas.width); desk_put32(message.data+16,(unsigned)u->canvas.height);
    wm_send(a,&message); step(label);
}
static void row_disk_tools(unsigned m)
{
    row_name="disk tools"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,40,50);
    disk_ui_scenario(disk_ui_present,a);
    app_close(a); step("disk tools close exposes desktop"); wm_end();
}
static void row_network_tools(unsigned m)
{
    row_name="G26 browser windows and Internet dialogs";wm_begin(m,1);
    int window=wm_v3_window(DESK_V3_OVERLAPPED,-1,160,72,260,180);assert(window>=0);
    struct desk_client *c=&d.clients[window];
    struct ciuki_message request;const char *url="http://example.test/download";unsigned n=(unsigned)strlen(url);
    v3msg(&request,DESK_LAUNCH,4+n,c->v3_id,c->v3_generation);
    desk_put32(request.data+16,n);memcpy(request.data+20,url,n);
    snprintf(d.clients[v3_root].application,sizeof(d.clients[v3_root].application),"other");
    assert(desk_v3_receive(&d,v3_root,&request)==-EPERM);step("untrusted launch refused");
    snprintf(d.clients[v3_root].application,sizeof(d.clients[v3_root].application),"netsurf");
    assert(!desk_v3_receive(&d,v3_root,&request));assert(last_app);step("new browser launch queued");
    struct fake_app *child=last_app;app_spawned(child);app_create_window(child);step("new browser window visible");
    app_paint(child,0,0,(unsigned)child->w,(unsigned)child->h,0x13579);step("new browser first frame");
    /* Application widgets/dialogs publish damage through the common client
     * path. Their state transitions are exercised by G26's app host tests. */
    app_paint(child,12,24,120,64,0x24680);step("download Save dialog opens");
    app_paint(child,12,24,120,64,0x13579);step("Save dialog closes");
    struct fake_app *panel=app_open("control",320,220,220,100);step("Internet Properties opens");
    app_paint(panel,20,50,240,120,0xabcdef);step("Internet Properties apply status");
    wm_end();
}
static void row_disk_maintenance(unsigned m)
{
    row_name="disk maintenance"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,40,50);
    maintenance_ui_scenario(disk_ui_present,a);
    app_close(a); step("disk maintenance close exposes desktop"); wm_end();
}
static void row_copy_disk(unsigned m)
{
    row_name="copy disk"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,40,50);
    copy_disk_scenario(disk_ui_present,a);
    app_close(a); step("copy disk closes"); wm_end();
}
static void row_backup(unsigned m)
{
    row_name="backup"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,40,50);
    backup_ui_scenario(disk_ui_present,a);
    app_close(a); step("backup closes"); wm_end();
}
static void row_blank_media(unsigned m)
{
    row_name="blank media"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,40,50);
    blank_ui_scenario(disk_ui_present,a);
    app_close(a); step("blank media closes"); wm_end();
}
/* fx-usbstick rounds 4-5: the Format dialog's exFAT choice, a 3 TiB disk and
 * an 11-character accented label (disk_ui_scenario.h exfat_ui_scenario). */
static void row_exfat_media(unsigned m)
{
    row_name="exfat media"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,40,50);
    exfat_ui_scenario(disk_ui_present,a);
    app_close(a); step("exfat media closes"); wm_end();
}
static void row_disk_terminal(unsigned m)
{
    row_name="disk terminal"; wm_begin(m,1);
    struct fake_app *a=app_open("terminal",560,400,40,50);
    uint32_t *pixels=calloc(560*400,4); struct du_ui *u=calloc(1,sizeof(*u)); assert(pixels && u);
    du_init(u,pixels,560,400);
    static const char *const states[]={"FDISK: Do you wish to enable large disk support (Y/N)?",
        "FDISK: Number  Active  Type  Start LBA  Sectors", "FDISK: No changes written. Add YES to confirm.",
        "FDISK: Partition table saved and verified. Restart before use.",
        "BACKUP: Reading catalogue and file checksums...", "RESTORE: 3 files restored, 1 skipped.",
        "FDISK: Boot disk is busy. No partition changes written."};
    for (unsigned k=0;k<sizeof(states)/sizeof(*states);k++) {
        du_fill(&u->canvas,(struct du_rect){0,0,560,400},DU_WINDOW);
        du_text(&u->canvas,8,12,states[k],DU_INK);
        /* Terminal's command completion invalidates its content rectangle;
         * here the real desktop handles the same client DAMAGE publication. */
        disk_ui_present(u,states[k],a);
    }
    free(u); free(pixels); app_close(a); step("disk terminal closes"); wm_end();
}
static void row_appearance(unsigned m)
{
    row_name="display appearance"; wm_begin(m,1);
    (void)app_open("files",300,200,40,50);
    desk_theme_changed(&d); step("custom desktop colour applied");
    assert(!desk_theme_use("Platinum")); desk_theme_changed(&d); step("appearance scheme applied");
    wm_end();
}
/* G23 rows appended after the existing row 42; do not renumber old scenarios. */
static void row_item_appearance(unsigned m)
{
    row_name="appearance items"; wm_begin(m,1);
    (void)app_open("files",300,200,40,50);
    for(int scheme=0;scheme<AP_BUILTINS;scheme++) {
        assert(!cfg_scheme_use(&d.sh.cfg,ap_builtin_name(scheme)));
        desk_shell_apply(&d); step("named scheme palette and caption gradients");
    }
    d.sh.cfg.appearance.item[AP_ACTIVE_TITLE].points=18;
    d.sh.cfg.appearance.item[AP_MENU].font=DESK_FONT_MONO;
    desk_shell_apply(&d); step("per item fonts applied");
    wm_end();
}
static void row_effects(unsigned m)
{
    row_name="display effects"; wm_begin(m,1);
    struct fake_app *a=app_open("files",260,180,40,50);
    assert(!cfg_scheme_use(&d.sh.cfg,"Windows Standard"));
    d.sh.cfg.document_icon=d.sh.cfg.recycle_icon=1;
    d.sh.cfg.appearance.effects=AP_LARGE_ICONS|AP_MENU_ANIMATION;
    desk_shell_apply(&d); step("large icons and binary fonts");
    struct desk_box f=d.clients[a->slot].frame;
    pointer_to(f.x+60,f.y+8); press(CIUKI_BUTTON_LEFT,1);
    pointer_to(d.mouse_x+30,d.mouse_y+20); assert(d.geometry_outline); step("outline drag");
    assert(d.clients[a->slot].frame.x==f.x);
    press(CIUKI_BUTTON_LEFT,0); assert(!d.geometry_outline); step("outline drag committed");
    desk_menu_open(&d,SH_MENU_START,0,0);
    for(unsigned i=0;i<8;i++) step("animated menu reveal");
    desk_menu_close(&d); step("animated menu dismissed");
    wm_end();
}
static void row_dpi(unsigned m)
{
    row_name="display dpi"; wm_begin(m,1);
    (void)app_open("files",260,180,40,50);
    assert(!cfg_scheme_use(&d.sh.cfg,"Windows Standard"));
    static const unsigned values[]={96,120,144,192,96};
    for(unsigned i=0;i<sizeof(values)/sizeof(*values);i++) {
        d.sh.cfg.appearance.dpi=(uint16_t)values[i]; desk_shell_apply(&d);
        assert(desk_shell_icon("folder",desk_scale(48))); step("desktop DPI changed");
    }
    wm_end();
}
static void row_desktop_themes(unsigned m)
{
    row_name="desktop themes"; wm_begin(m,1);
    (void)app_open("files",260,180,40,50);
    struct sound_scheme sounds={0};
    assert(!cfg_scheme_use(&d.sh.cfg,"Windows Standard"));
    assert(!cfg_desktop_theme_save(&d.sh.cfg,"Captured theme",&sounds));
    for(int pointer=0;pointer<3;pointer++) {
        d.sh.cfg.pointer_scheme=pointer;
        d.sh.cfg.appearance.effects^=AP_LARGE_ICONS;
        desk_shell_apply(&d); step("package pointer and icon effects");
    }
    assert(!cfg_desktop_theme_use(&d.sh.cfg,"Captured theme",&sounds));
    desk_shell_apply(&d); step("package restored");
    assert(!cfg_desktop_theme_delete(&d.sh.cfg,"Captured theme"));
    wm_end();
}
static void row_background_browse(unsigned m)
{
    row_name="background browse"; wm_begin(m,1);
    (void)app_open("files",260,180,40,50);
    strcpy(d.sh.cfg.wallpaper,"pattern:3"); desk_shell_apply(&d); step("browsed background committed");
    wm_end();
}
static void row_advanced_fonts(unsigned m)
{
    row_name="advanced font sheet"; wm_begin(m,1);
    struct fake_app *a=app_open("control",420,320,40,50);
    /* The property sheet belongs to the client; real dialog controls are
     * exercised by control_modes_test.c. The WM sees ordinary client damage. */
    app_fill(a,0xc0c0c0); step("Advanced General sheet opened");
    app_fill(a,0xc0c0c1); step("custom font sample changed");
    app_fill(a,0xc0c0c0); step("Advanced Cancel restored");
    wm_end();
}
/* ---- G4: the taskbar menu, window arrangement and the Windows-key shortcuts ---- */
static void win_chord(int code) { key(0x15b,1); tap(code); key(0x15b,0); }
static void bar_right_click(int top) { click(top ? 300 : (int)d.width-60,top ? 10 : (int)d.height-16,CIUKI_BUTTON_RIGHT); }
static void menu_item_click(int k)
{
    struct sh_menu *menu=&d.sh.menus[0]; int y=menu->box.y+3;
    for (int j=0;j<k;j++) y+=menu->items[j].flags&SH_ITEM_SEPARATOR ? SH_SEPARATOR : menu->row_h;
    pointer_to(menu->box.x+20,y+menu->row_h/2); press(CIUKI_BUTTON_LEFT,1); press(CIUKI_BUTTON_LEFT,0);
}
static void row_taskbar_menu(unsigned m)
{
    /* The empty taskbar and the empty top bar open the Windows 98 taskbar
     * menu (TrackPopupMenu at the cursor, above the bar when it would leave
     * the screen); hot rows and the menu's box are repainted; an item runs
     * through the mouse or its access key and the menu goes. */
    row_name="taskbar menu"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,40,60); struct fake_app *b=app_open("calc",220,150,260,140); (void)a; (void)b;
    bar_right_click(0); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASKBAR); step("menu on the empty taskbar");
    pointer_to(d.sh.menus[0].box.x+20,d.sh.menus[0].box.y+30); step("hot row"); pointer_to(d.sh.menus[0].box.x+20,d.sh.menus[0].box.y+60); step("next hot row");
    tap(DU_KEY_ESC); step("dismissed");
    bar_right_click(1); assert(d.sh.levels); step("menu on the top bar");
    click(500,300,CIUKI_BUTTON_LEFT); step("dismissed by a click");
    bar_right_click(0); menu_item_click(0); assert(!d.sh.levels); step("Cascade Windows");
    bar_right_click(0); assert(d.sh.menus[0].count==8); step("menu with Undo Cascade");
    menu_item_click(1); step("Tile Windows Horizontally");
    bar_right_click(0); tap(0x2f); assert(!d.sh.levels); step("Tile Windows Vertically by its access key");
    bar_right_click(0); tap(0x32); step("Minimize All Windows by its access key");
    bar_right_click(0); tap(0x16); step("Undo Minimize All by its access key");
    bar_right_click(0); tap(0x13); step("Properties launches the Control Panel");
    wm_end();
}
static void row_arrange(unsigned m)
{
    /* CascadeWindows / TileWindows: SetWindowPos on every window in one
     * pass (EndDeferWindowPos): the old and the new boxes of all of them
     * are repainted; maximised and shaded windows are restored first; a
     * window under a modal question, a minimised one and a topmost one keep
     * their place; Undo puts everything back. */
    row_name="arrange"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,40,60), *b=app_open("calc",220,150,260,140), *c=app_open("ciuknote",260,180,120,220);
    struct fake_app *e=app_open("terminal",240,160,360,80);
    int v=wm_v3_window(DESK_V3_OVERLAPPED|DESK_V3_TOPMOST,-1,400,300,200,150); assert(v>=0); step("four windows and a topmost Win32 window");
    desk_zoom(&d,c->slot); desk_collapse(&d,e->slot); step("one maximised, one shaded");
    assert(desk_arrange(&d,DESK_ARRANGE_CASCADE)>=3); step("Cascade Windows");
    assert(desk_arrange_undo(&d)>0); step("Undo Cascade");
    assert(desk_arrange(&d,DESK_ARRANGE_TILE_V)>=3); step("Tile Windows Vertically");
    for (unsigned k=0;k<8;k++) { app_paint(a,0,0,(unsigned)a->w,(unsigned)a->h,k*0x090909u); app_paint(b,0,0,40,40,k); turn(25000000ull); wm_frame("windows repaint while tiled"); }
    assert(desk_arrange(&d,DESK_ARRANGE_TILE_H)>=3); step("Tile Windows Horizontally");
    app_paint(a,0,0,(unsigned)a->w,(unsigned)a->h,0x3a3a3a); step("the first frame after the resize");
    desk_minimize(&d,b->slot); assert(desk_arrange(&d,DESK_ARRANGE_CASCADE)>=1); step("Cascade with a minimised window");
    desk_focus(&d,a->slot); desk_shell_message(&d,"Question","A modal question.",0); step("a window with a modal question");
    assert(desk_arrange(&d,DESK_ARRANGE_TILE_V)>=1); step("Tile: the owner and its question stay");
    desk_request_close(&d,d.focus); step("question closed");
    app_close(c); assert(desk_arrange_undo(&d)>=0); step("Undo after a window closed");
    wm_end();
}
static void row_minimize_all(unsigned m)
{
    /* Minimize All Windows, Show Desktop (Win+D toggles), Win+M and
     * Shift+Win+M, Alt+M: windows leave to the taskbar at once (no
     * caption animation), the desktop is active, the undo brings them back
     * with the window that was active. */
    row_name="minimize all"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,40,60), *b=app_open("calc",220,150,260,140), *c=app_open("ciuknote",260,180,120,220);
    (void)a; (void)b; (void)c;
    desk_shell_message(&d,"Owned","A dialog.",0); step("a dialog owned by the active window");
    win_chord(0x20); assert(d.focus<0 && !d.sh.levels); step("Win+D");
    win_chord(0x20); assert(d.focus>=0); step("Win+D again");
    win_chord(0x32); step("Win+M");
    key(0x2a,1); win_chord(0x32); key(0x2a,0); step("Shift+Win+M");
    click(DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2,CIUKI_BUTTON_LEFT); assert(d.sh.levels); win_chord(0x20); assert(!d.sh.levels); step("Win+D with the Start menu open");
    key(0x38,1); tap(0x32); key(0x38,0); step("Alt+M on the desktop");
    desk_arrange_undo(&d); step("Undo Minimize All");
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,300,200,180,120); assert(v>=0); step("a Win32 window");
    win_chord(0x20); step("Win+D with a Win32 window"); win_chord(0x20); step("and back");
    wm_end();
}
static void assert_screen_rgb(int x, int y, uint32_t rgb)
{
    rgb&=0xffffffu;
    if (pixel_bpp==16) rgb=((rgb>>8)&0xf800)|((rgb>>5)&0x07e0)|((rgb>>3)&31);
    assert(screen_pixel(x,y)==rgb);
}
static void warm_window_caches(void)
{
    for (unsigned k=0;k<128;k++) {
        /* Idle service must keep answering liveness probes: a synthetic
         * hung-caption repaint could merge away the cache-sized damage. */
        turn(100000000ull); app_answer_pings();
        for (int i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *c=&d.clients[i];
            if (c->version!=DESK_V3_VERSION || !c->window || !c->ping_pending) continue;
            struct ciuki_message pong; v3msg(&pong,DESK_PONG,4,c->v3_id,c->v3_generation);
            desk_put32(pong.data+16,c->serial); assert(!desk_v3_receive(&d,v3_root,&pong));
        }
        /* Match the desktop turn: drain an owed animation/hold frame before
         * idle caching. Advancing heartbeats alone can end the motion while
         * leaving its final hold uncommitted, which is not an idle desktop. */
        if (desk_frame_due(&d,wm_clock)) wm_frame("settle frame before idle cache warm");
        uint64_t before=d.stats.cache_check_px;
        desk_accel_cache_step(&d,wm_clock);
        assert(d.stats.cache_check_px-before<=65536);
    }
}
static void row_desktop_cache_visibility(unsigned m)
{
    row_name="fx-enginecache desktop visibility"; wm_begin(m,1);
    strcpy(d.sh.cfg.wallpaper,"none"); d.sh.cfg.wallpaper_pattern=0; d.sh.cfg.desktop_color=0x2b4a63;
    d.sh.wall_valid=0; assert(!desk_shell_wallpaper_update(&d));
    struct fake_app *ordinary=app_open("calc",160,90,40,70);
    int tool=wm_v3_window(DESK_V3_TOOL,-1,300,120,180,100);
    int popup=wm_v3_window(DESK_V3_POPUP,-1,80,300,128,60);
    int top=wm_v3_window(DESK_V3_TOOL|DESK_V3_TOPMOST,-1,360,170,128,80);
    assert(tool>=0 && popup>=0 && top>=0);
    pointer_to(560,400);
    step("tool and popup surfaces visible before Show Desktop");
    if (m==WM_CACHE) {
        /* Populate the actual T23 window cache, without periodic whole-window
         * rescans or unbounded idle work. The tool and topmost tool fit. */
        warm_window_caches();
        int found=0;
        for (unsigned k=1;k<DESK_VRAM_ENTRIES;k++)
            if (d.vram[k].kind==DESK_VRAM_WINDOW && d.vram[k].client==tool && d.vram[k].valid) found=1;
        assert(found);
    }
    assert(desk_show_desktop(&d)>0 && d.sh.desktop_raised);
    assert(d.clients[ordinary->slot].minimized);
    assert(!d.clients[tool].minimized && !d.clients[popup].minimized && !d.clients[top].minimized);
    assert(!desk_scene_visible(&d,&d.clients[tool]) && !desk_scene_visible(&d,&d.clients[popup]));
    assert(desk_scene_visible(&d,&d.clients[top]));
    step("desktop covers unminimized tool and popup; topmost tool stays visible");
    struct desk_box tb=desk_content(&d.clients[tool]), pb=desk_content(&d.clients[popup]), topb=desk_content(&d.clients[top]);
    uint32_t tool_bg=0x2b4a63, popup_bg=0x2b4a63;
    assert_screen_rgb(tb.x+10,tb.y+10,tool_bg);
    assert_screen_rgb(pb.x+10,pb.y+10,popup_bg);
    assert_screen_rgb(topb.x+10,topb.y+10,d.clients[top].pixels[10*d.clients[top].info.width+10]);
    uint32_t old_tool=d.clients[tool].pixels[10*180+10];
    fill_pattern(tool,0x314159); any_damage(tool,0,0,180,100);
    assert(d.clients[tool].pixels[10*180+10]!=old_tool);
    fill_pattern(popup,0xd3af46); any_damage(popup,0,0,128,60);
    step("hidden backing stores change without appearing through the desktop");
    assert_screen_rgb(tb.x+10,tb.y+10,tool_bg);
    assert_screen_rgb(pb.x+10,pb.y+10,popup_bg);
    assert(desk_show_desktop(&d)>0 && !d.sh.desktop_raised);
    assert(!d.clients[ordinary->slot].minimized);
    step("restoring windows exposes their new pixels before cache maintenance");
    assert_screen_rgb(tb.x+10,tb.y+10,d.clients[tool].pixels[10*180+10]);
    assert_screen_rgb(pb.x+10,pb.y+10,d.clients[popup].pixels[10*128+10]);
    if (m==WM_CACHE) {
        warm_window_caches();
        unsigned before=cache_copies;
        desk_damage_add(&d.damage,desk_content(&d.clients[tool]),d.width,d.height);
        step("restored surface is served by its refreshed window cache");
        assert(cache_copies>before);
    }
    wm_end();
    printf("PASS fx-enginecache %s: hidden tools/popups, visible topmost, changed surfaces on restore%s\n",
           wm_names[m],m==WM_CACHE ? ", bounded cache refresh and cache reuse" : "");
}
static void row_win_keys(unsigned m)
{
    /* The other Windows-key shortcuts, the taskbar's keyboard focus and
     * the access keys: each opens or moves something the screen shows. */
    row_name="windows keys"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,40,60), *b=app_open("calc",220,150,260,140), *c=app_open("ciuknote",260,180,120,220);
    (void)a; (void)b; (void)c;
    win_chord(0x13); assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_RUN); step("Win+R");
    desk_request_close(&d,d.focus); step("Run closed");
    win_chord(0x21); step("Win+F: Find"); desk_request_close(&d,d.focus);
    win_chord(0x12); step("Win+E"); win_chord(0x200); step("Win+Break"); win_chord(0x3b); step("Win+F1");
    win_chord(DU_KEY_TAB); assert(d.sh.taskbar_key); step("Win+Tab: a task button in focus");
    win_chord(DU_KEY_TAB); step("Win+Tab again"); tap(DU_KEY_ENTER); step("Enter activates");
    key(0x1d,1); tap(DU_KEY_ESC); key(0x1d,0); assert(d.sh.levels); step("Ctrl+Esc");
    tap(DU_KEY_ESC); assert(d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS); step("Esc: the Start button in focus");
    tap(DU_KEY_TAB); step("Tab: the first task button"); tap(DU_KEY_RIGHT); step("Right");
    tap(0x15d); assert(d.sh.levels); step("Menu key: the button's menu"); tap(DU_KEY_ESC); step("menu closed");
    tap(DU_KEY_HOME); tap(DU_KEY_ENTER); assert(d.sh.levels); step("Enter on Start"); tap(0x13); step("Run by its access key");
    desk_request_close(&d,d.focus); step("Run closed");
    key(0x38,1); tap(0x40); key(0x38,0); step("Alt+F6");
    click(600,300,CIUKI_BUTTON_LEFT); tap(0x15d); assert(d.sh.levels); step("Menu key on the desktop"); tap(DU_KEY_ESC);
    key(0x2a,1); tap(DU_KEY_F10); key(0x2a,0); step("Shift+F10"); tap(DU_KEY_ESC);
    tap(0x3d); step("F3: Find"); desk_request_close(&d,d.focus);
    wm_end();
}
static void row_caption_icon(unsigned m)
{
    /* The caption icon of the Ciuki Blue theme: a click opens the window
     * menu under it, a double click closes the window. */
    row_name="caption icon"; wm_begin(m,1);
    assert(!desk_theme_use("Ciuki Blue")); desk_theme_changed(&d); step("Ciuki Blue");
    struct fake_app *a=app_open("files",300,200,40,60), *b=app_open("calc",220,150,260,140); (void)b;
    struct desk_box icon=desk_caption_icon_box(&d,&d.clients[a->slot]); assert(icon.w==16);
    click(icon.x+8,icon.y+8,CIUKI_BUTTON_LEFT); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK); step("the window menu under the icon");
    tap(0x2d); step("Maximize by its access key"); desk_zoom(&d,a->slot); step("restored");
    icon=desk_caption_icon_box(&d,&d.clients[a->slot]);
    click(icon.x+8,icon.y+8,CIUKI_BUTTON_LEFT); click(icon.x+8,icon.y+8,CIUKI_BUTTON_LEFT); step("double click: Closing");
    app_close(a); step("destroyed");
    assert(!desk_theme_use("Platinum")); desk_theme_changed(&d); step("Platinum");
    wm_end();
}
static void row_g8_menus(unsigned m)
{
    row_name="G8 file operations"; wm_begin(m,1);
    desk_menu_open(&d,SH_MENU_DESKTOP,600,450); step("Undo and Paste Shortcut desktop menu");
    desk_menu_close(&d); step("desktop menu dismissed");
    desk_menu_open(&d,SH_MENU_NEW,580,430);
    unsigned marked=0;
    for (int k=0;k<d.sh.menus[0].count;k++) {
        const struct sh_item *it=&d.sh.menus[0].items[k];
        if (it->action==SH_ACT_FILE && (it->arg==DF_BITMAP || it->arg==DF_SHORTCUT)) {
            assert(it->mark==1); marked++;
        }
    }
    assert(marked==2); /* G8/G19 labels must retain their access-key underlines. */
    step("New Bitmap, Shortcut and registered document menu");
    desk_menu_close(&d); step("New menu dismissed");
    d.sh.dnd.allowed=FM_EFFECTS; d.sh.dnd.effect=FM_EFFECT_LINK;
    desk_menu_open(&d,SH_MENU_DRAG,600,430);
    assert(d.sh.menus[0].items[2].arg==FM_EFFECT_LINK && !(d.sh.menus[0].items[2].flags&SH_ITEM_DISABLED));
    step("Create Shortcut Here enabled and default"); desk_menu_close(&d); step("link menu dismissed");
    wm_end();
}
static void widget_damage(struct fake_app *a)
{
    struct ciuki_message m;shell_message(&m,DESK_DAMAGE,24);
    desk_put32(m.data+12,240);desk_put32(m.data+16,180);wm_send(a,&m);
}
static unsigned widget_characters[2],widget_character_count;
static void widget_character(struct du_ui *ui,const struct du_event *event,void *ctx)
{
    (void)ui;(void)ctx;
    if(event->type==DU_EV_KEY && event->ch) {assert(widget_character_count<2);widget_characters[widget_character_count++]=event->ch;}
}
static void widget_key(struct du_ui *u,unsigned code,int value)
{struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)code,.value=value};du_input(u,&e);}
static void widget_tap(struct du_ui *u,unsigned code)
{widget_key(u,code,1);widget_key(u,code,0);}
static void row_input_text(unsigned m)
{
    row_name="input text and blink";wm_begin(m,1);
    struct fake_app *a=app_open("control",240,180,200,80);
    static struct du_ui ui;static uint32_t pixels[240*180];
    du_init(&ui,pixels,240,180);ui.input_layout=1;
    struct du_widget *edit=du_add(&ui,DU_EDIT,1,(struct du_rect){10,10,210,24},"");assert(edit);du_focus(&ui,1);
    widget_key(&ui,0x2a,1);widget_tap(&ui,0x0d);widget_key(&ui,0x2a,0);assert(!edit->text[0]);
    widget_tap(&ui,0x12);assert(!strcmp(edit->text,"\xc3\xaa"));
    widget_key(&ui,0x2a,1);widget_tap(&ui,0x0d);widget_key(&ui,0x2a,0);widget_tap(&ui,0x2d);
    assert(!strcmp(edit->text,"\xc3\xaa^x"));
    widget_key(&ui,0x2a,1);widget_tap(&ui,0x0d);widget_key(&ui,0x2a,0);widget_tap(&ui,0x39);
    assert(!strcmp(edit->text,"\xc3\xaa^x^"));
    widget_key(&ui,0x138,1);widget_tap(&ui,0x12);widget_key(&ui,0x138,0);
    assert(!strcmp(edit->text,"\xc3\xaa^x^\xe2\x82\xac"));
    widget_key(&ui,0x2a,1);widget_tap(&ui,0x0d);widget_key(&ui,0x2a,0);du_window_focus(&ui,0);du_window_focus(&ui,1);
    assert(!ui.input_dead);widget_tap(&ui,0x1e);assert(strstr(edit->text,"a"));
    du_render(&ui);
    memcpy((void *)d.clients[a->slot].pixels,pixels,sizeof(pixels));widget_damage(a);step("native UTF-8 composed text");
    ui.input_blink_ms=100;ui.input_caret_on=1;ui.input_caret_deadline=100000000;du_tick(&ui,100000000);assert(!ui.input_caret_on);
    du_render(&ui);memcpy((void *)d.clients[a->slot].pixels,pixels,sizeof(pixels));widget_damage(a);step("caret blink off damage");
    du_tick(&ui,200000000);assert(ui.input_caret_on);du_render(&ui);
    memcpy((void *)d.clients[a->slot].pixels,pixels,sizeof(pixels));widget_damage(a);step("caret blink on damage");
    ui.input_blink_ms=0;ui.input_caret_on=1;du_tick(&ui,900000000);assert(ui.input_caret_on);
    struct du_widget *scroll=du_add(&ui,DU_SCROLLBAR,2,(struct du_rect){10,70,200,18},"");assert(scroll);scroll->total=100;scroll->page=10;scroll->vertical=0;
    ui.mouse_x=20;ui.mouse_y=75;struct ciuki_input_event wheel={.type=CIUKI_INPUT_WHEEL,.value=-1};
    ui.input_wheel_lines=7;du_input(&ui,&wheel);assert(scroll->value==7);
    ui.input_wheel_lines=0;du_input(&ui,&wheel);assert(scroll->value==7);
    ui.input_wheel_lines=101;du_input(&ui,&wheel);assert(scroll->value==17);
    du_render(&ui);memcpy((void *)d.clients[a->slot].pixels,pixels,sizeof(pixels));widget_damage(a);step("wheel lines and page scroll");
    static struct ciuki_settings cfg,parsed;static char text[CFG_TEXT_MAX];cfg_defaults(&cfg);
    cfg.repeat_delay=3;cfg.repeat_speed=0;cfg.mouse_swap=1;cfg.mouse_trails=7;cfg.pointer_scheme=2;cfg.wheel_lines=101;cfg.cursor_blink_ms=0;
    strcpy(cfg.extra,"foreign=value\n");size_t n=cfg_format(&cfg,text,sizeof(text));assert(n);cfg_defaults(&parsed);
    assert(!cfg_parse(&parsed,text,n) && parsed.repeat_delay==3 && parsed.repeat_speed==0 && parsed.mouse_swap && parsed.mouse_trails==7 && parsed.pointer_scheme==2 && parsed.wheel_lines==101 && !parsed.cursor_blink_ms && strstr(parsed.extra,"foreign=value"));
    assert(cfg_parse(&parsed,"repeat_speed=32\nrepeat_delay=4\nmouse_trails=8\n",strlen("repeat_speed=32\nrepeat_delay=4\nmouse_trails=8\n"))==3);
    ui.focus=-1;ui.event=widget_character;widget_character_count=0;
    widget_key(&ui,0x2a,1);widget_tap(&ui,0x0d);widget_key(&ui,0x2a,0);widget_tap(&ui,0x2d);
    assert(widget_character_count==2 && widget_characters[0]=='^' && widget_characters[1]=='x');ui.event=NULL;
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN);assert(run>=0);
    d.sh.cfg.cursor_blink_ms=100;d.shell_caret_next=0;d.shell_caret_hidden=0;
    desk_shell_tick(&d);step("shell Run caret starts visible");
    turn(100000000);assert(d.shell_caret_hidden);step("shell Run caret blink off");
    turn(100000000);assert(!d.shell_caret_hidden);step("shell Run caret blink on");
    d.sh.cfg.cursor_blink_ms=0;turn(100000000);assert(!d.shell_caret_hidden);step("shell Run steady caret");
    desk_focus(&d,a->slot);step("shell Run caret removed on focus loss");
    desk_focus(&d,run);step("shell Run caret restored on activation");
    wm_end();
}
/* G12: new screen-changing events are checked on every presenter. */
static void row_input_preferences(unsigned m)
{
    row_name="input preferences";wm_begin(m,1);
    struct fake_app *a=app_open("control",240,180,200,80);
    struct ciuki_message setting;
    shell_message(&setting,DESK_INPUT_SETTINGS,16);
    desk_put32(setting.data+4,DESK_INPUT_SCHEME);desk_put32(setting.data+8,1);desk_put32(setting.data+12,1);
    wm_send(a,&setting);assert(d.sh.cfg.pointer_scheme==1 && d.sh.want_save);pointer_wait(&d);step("large pointer applied");
    pointer_to(0,0);step("large pointer clipped at top left");
    pointer_to((int)d.width-1,(int)d.height-1);step("large pointer clipped at bottom right");
    pointer_to(390,270);step("large pointer over a client");
    d.sh.cfg.pointer_scheme=3;desk_preferences_changed(&d);pointer_wait(&d);step("64 pixel extra-large pointer");
    pointer_to(0,0);step("64 pixel pointer clipped at top left");
    pointer_to((int)d.width-1,(int)d.height-1);step("64 pixel pointer clipped at bottom right");
    d.sh.cfg.pointer_scheme=6;desk_preferences_changed(&d);d.cursor_shape=DESK_CURSOR_BUSY;pointer_wait(&d);step("animated hourglass first frame");
    turn(150000000);step("animated hourglass compositor deadline");
    d.sh.cfg.pointer_scheme=2;desk_preferences_changed(&d);pointer_wait(&d);step("inverted pointer applied");
    pointer_to(415,260);step("inverted pointer follows the mouse");
    d.sh.cfg.mouse_trails=7;desk_preferences_changed(&d);step("trails enabled");
    for(int k=0;k<10;k++){pointer_to(280+k*9,200+k*3);step("trail footprints restored");}
    turn(200000000);step("stationary trail expiry");assert(!d.pointer_trail_count);
    d.sh.cfg.pointer_scheme=0;d.sh.cfg.mouse_trails=0;desk_preferences_changed(&d);pointer_wait(&d);step("hardware pointer restored");
    unsigned layout=d.sh.cfg.keyboard;
    key(0x38,1);key(0x2a,1);assert(d.sh.cfg.keyboard==(int)layout);step("Left Alt+Shift waits for release");
    key(0x2a,2);assert(d.sh.cfg.keyboard==(int)layout);key(0x2a,0);key(0x38,0);assert(d.sh.cfg.keyboard==(int)(layout^1));step("language chord released");
    key(0x138,1);tap(0x2a);key(0x138,0);assert(d.sh.cfg.keyboard==(int)(layout^1));step("AltGr does not switch layout");
    key(0x2a,1);key(0x38,1);assert(d.sh.cfg.keyboard==(int)(layout^1));key(0x38,0);key(0x2a,0);assert(d.sh.cfg.keyboard==(int)layout);
    assert(!d.sh.levels);step("Shift then Left Alt switches without opening a menu");
    assert(!cfg_keyboard_add(&d.sh.cfg,CFG_KEYS_DE));d.sh.cfg.keyboard=CFG_KEYS_IT;
    d.sh.cfg.layout_switch=CFG_SWITCH_CTRL_SHIFT;
    key(0x1d,1);key(0x36,1);assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
    key(0x36,2);assert(d.sh.cfg.keyboard==CFG_KEYS_IT);key(0x36,0);key(0x1d,0);assert(d.sh.cfg.keyboard==CFG_KEYS_DE);
    step("Ctrl+Shift selects the next installed layout once");
    key(0x2a,1);key(0x11d,1);assert(d.sh.cfg.keyboard==CFG_KEYS_DE);
    key(0x11d,0);key(0x2a,0);assert(d.sh.cfg.keyboard==CFG_KEYS_US);step("Shift then right Ctrl switches");
    d.sh.cfg.layout_switch=CFG_SWITCH_NONE;
    key(0x1d,1);tap(0x2a);key(0x1d,0);assert(d.sh.cfg.keyboard==CFG_KEYS_US);
    key(0x38,1);tap(0x2a);key(0x38,0);assert(d.sh.cfg.keyboard==CFG_KEYS_US);
    assert(desk_shell_tray_icon_box(&d,SH_TRAY_LANGUAGE).w);step("None retains the independently selected indicator");
    d.sh.cfg.language_indicator=0;desk_preferences_changed(&d);assert(!desk_shell_tray_icon_box(&d,SH_TRAY_LANGUAGE).w);
    step("indicator hidden independently of switch choice");
    d.sh.cfg.language_indicator=1;d.sh.cfg.layout_switch=CFG_SWITCH_CTRL_SHIFT;desk_preferences_changed(&d);
    key(0x138,1);key(0x1d,1);tap(0x2a);key(0x1d,0);key(0x138,0);
    assert(d.sh.cfg.keyboard==CFG_KEYS_US);step("AltGr with Ctrl and Shift never switches");
    d.sh.cfg.keyboard=CFG_KEYS_DE;desk_preferences_changed(&d);
    int label_x,label_y;assert(!strcmp(desk_shell_language_label(&d,&label_x,&label_y),"DE"));
    step("additional layout language indicator");
    d.sh.cfg.mouse_swap=1;desk_preferences_changed(&d);
    pointer_to(300,360);press(CIUKI_BUTTON_RIGHT,1);assert(d.buttons&1);press(CIUKI_BUTTON_RIGHT,0);step("left handed button release");
    desk_put32(setting.data+4,DESK_INPUT_DELAY);desk_put32(setting.data+8,3);desk_put32(setting.data+12,0);
    wm_send(a,&setting);assert(d.sh.cfg.repeat_delay==3 && (d.input_volatile_mask&2));
    static struct ciuki_settings durable;desk_preferences_persistent(&d,&durable);assert(durable.repeat_delay==1);
    step("session SPI value");
    desk_put32(setting.data+8,4);wm_send(a,&setting);assert(d.sh.cfg.repeat_delay==3);step("invalid value rejected");
    desk_put32(setting.data+8,2);desk_put32(setting.data+12,1);wm_send(a,&setting);
    assert(d.sh.cfg.repeat_delay==2 && !(d.input_volatile_mask&2));desk_preferences_persistent(&d,&durable);assert(durable.repeat_delay==2);step("durable SPI value");
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,450,100,160,100);assert(v>=0);
    int peer=(int)d.clients[v].v3_peer-1;assert(peer>=0);
    struct ciuki_message request;desk_v3_message(&request,DESK_INPUT_SETTINGS,12,1234,0,0);
    request.sender_pid=d.clients[peer].pid;desk_put32(request.data+16,DESK_INPUT_WHEEL);desk_put32(request.data+20,7);desk_put32(request.data+24,3);
    assert(!desk_v3_receive(&d,peer,&request) && d.sh.cfg.wheel_lines==7);step("Win32 global session setter");
    desk_put32(request.data+20,102);assert(desk_v3_receive(&d,peer,&request)==-EINVAL && d.sh.cfg.wheel_lines==7);step("Win32 invalid value refused");
    d.sh.cfg.keyboard=CFG_KEYS_US;desk_preferences_changed(&d);desk_focus(&d,v);
    key(0x138,1);key(0x12,1);assert(d.text_routed);
    desk_flush(&d,peer);unsigned sent=fake_sent;
    struct ciuki_input_event text_event={.type=CIUKI_INPUT_TEXT,.code='e',.source=3,.monotonic_ns=d.now_ns};
    desk_input(&d,&text_event);desk_flush(&d,peer);
    int translated=0;
    for(unsigned n=sent;n<fake_sent && n<2048;n++)
        if(fake_messages[n].data[0]==DESK_V3_VERSION && fake_messages[n].data[1]==DESK_KEY &&
           desk_get32(fake_messages[n].data+28)==CIUKI_INPUT_TEXT) {
            assert(desk_get32(fake_messages[n].data+40)==0);translated++;
        }
    assert(translated==1);key(0x12,0);key(0x138,0);
    step("Win32 receives a translation trigger for its thread-local HKL");
    desk_focus(&d,a->slot);key(0x138,1);key(0x12,1);
    desk_flush(&d,a->slot);sent=fake_sent;
    desk_input(&d,&text_event);desk_flush(&d,a->slot);
    assert(fake_sent==sent);key(0x12,0);key(0x138,0);
    step("native input suppresses an unmapped AltGr key");
    wm_end();
}
static void dos_controls_frame(struct fake_app *a,struct dosbox_window *w,const uint32_t *guest,const char *what)
{
    struct desk_client *c=&d.clients[a->slot]; assert(c->info.width==640 && c->info.height==480);
    struct du_canvas canvas={(uint32_t *)c->pixels,640,480,{0,0,640,480}};
    db_paint(w,&canvas,guest);
    struct ciuki_message message; shell_message(&message,DESK_DAMAGE,24);
    desk_put32(message.data+12,640); desk_put32(message.data+16,480); wm_send(a,&message);
    step(what);
}
static void row_dos_controls(unsigned m)
{
    row_name="DOS toolbar/properties/selection"; wm_begin(m,1);
    struct fake_app *a=app_open("dosbox",640,480,0,0);
    uint32_t *guest=calloc(640u*480u,sizeof(*guest)); assert(guest);
    for (unsigned i=0;i<640*480;i++) guest[i]=(i*173u)&0xffffff;
    struct dosbox_window w={0}; dosbox_profile_default(&w.profile,"CUSTOM.EXE");
    dos_controls_frame(a,&w,guest,"DOS toolbar and intact scaled guest");
    w.pressed=1; dos_controls_frame(a,&w,guest,"toolbar button pressed");
    w.pressed=0; w.marking=w.selected=1; w.columns=80; w.rows=25;
    w.x0=2; w.y0=1; w.x1=16; w.y1=3; dos_controls_frame(a,&w,guest,"Mark selection");
    w.x1=22; w.y1=5; dos_controls_frame(a,&w,guest,"selection grows");
    w.marking=w.selected=0; db_notice(&w,"Text copied to the clipboard."); dos_controls_frame(a,&w,guest,"copy/cancel clears selection; notice");
    db_properties(&w); dos_controls_frame(a,&w,guest,"DOS Properties opened");
    for (int page=0;page<5;page++) { db_page(&w,page); dos_controls_frame(a,&w,guest,"property page selected"); }
    w.draft.idle=100; dos_controls_frame(a,&w,guest,"property value edited");
    w.properties=0; w.profile.zoom=2; w.profile.background=0; dos_controls_frame(a,&w,guest,"Apply/Cancel closes; font and background labels");
    w.scroll_y=64; w.scroll_x=64; dos_controls_frame(a,&w,guest,"font viewport scroll");
    w.profile.zoom=0; w.scroll_y=w.scroll_x=0; w.notice[0]=0; dos_controls_frame(a,&w,guest,"return to Fit");
    w.font_menu=1; w.font_choice=2; dos_controls_frame(a,&w,guest,"font size list opens and highlights a choice");
    w.font_menu=0; dos_controls_frame(a,&w,guest,"font size list closes");
    /* Real incremental mapping: only destination rows sampling source 17. */
    struct desk_client *c=&d.clients[a->slot];
    struct du_canvas canvas={(uint32_t *)c->pixels,640,480,{0,0,640,480}};
    uint32_t source[15]={0},damage[15]={0}; source[0]=1u<<17;
    for (unsigned x=0;x<640;x++) guest[17*640+x]^=0xffffff;
    db_paint_rows(&w,&canvas,guest,source,damage);
    for (unsigned y=0;y<480;y++) if (damage[y/32]&(1u<<(y%32))) {
        struct ciuki_message message; shell_message(&message,DESK_DAMAGE,24);
        desk_put32(message.data+8,y); desk_put32(message.data+12,640); desk_put32(message.data+16,1); wm_send(a,&message);
    }
    step("scaled incremental VGA damage");
    free(guest); wm_end();
}
static void row_printing(unsigned m)
{
    /* Print dialogs and queue rows live in a retained native client surface.
     * Exercise their real DAMAGE/exposure path, including a covered client
     * refreshing a queue while another window owns the focus. */
    row_name="printing";wm_begin(m,1);
    struct fake_app *queue=app_open("printers",300,240,180,100);step("Printers folder and queue created");
    app_paint(queue,0,0,300,240,0x112233);step("Add Printer wizard opens");
    app_paint(queue,20,70,250,90,0x442233);step("printer selection and default change");
    app_paint(queue,0,0,300,240,0x552233);step("wizard closes and printers refresh");
    struct fake_app *note=app_open("ciuknote",280,220,340,220);step("document covers part of queue");
    app_paint(note,10,15,260,190,0x774433);step("Print dialog opens");
    app_paint(note,10,15,260,190,0x884433);step("copies, range and print-to-file change");
    app_paint(queue,0,80,300,100,0x998877);step("covered queue: job queued, paused, resumed");
    app_paint(note,0,0,280,220,0xaa4433);step("Print cancelled exposes document");
    app_paint(note,10,15,260,190,0xbb4433);step("Page Setup opens");
    app_paint(note,10,15,260,190,0xcc4433);step("paper orientation and margins change");
    app_paint(note,0,0,280,220,0xdd4433);step("Page Setup closes");
    app_close(note);step("queue exposed after dialog client closes");
    app_paint(queue,0,80,300,100,0xee8877);step("queue cancels or purges job and refreshes");
    app_close(queue);step("queue closes");wm_end();
}
static void row_logon(unsigned m)
{
    row_name="G32 logon and password lock"; wm_begin(m,1);
    struct fake_app *a=app_open("files",300,200,60,60); (void)a;
    d.sh.users.count=2; strcpy(d.sh.users.names[0],"Alice"); strcpy(d.sh.users.names[1],"Bob");
    d.sh.users.ids[0]=1; d.sh.users.ids[1]=2; d.sh.users.flags=USERS_FLAGS;
    desk_logon_open(&d,1); step("optional logon conceals desktop and application");
    tap(DU_KEY_DOWN); assert(!strcmp(d.sh.user_request.name,"Bob")); step("Family Logon user selection");
    tap(DU_KEY_TAB); tap(0x1e); assert(!strcmp(d.sh.user_request.password,"a")); step("masked password and focus");
    tap(DU_KEY_ENTER); assert(d.sh.user_want); step("password verification pending");
    d.sh.user_want=0; d.sh.user_pending=1;
    struct users_view v=d.sh.users;
    desk_logon_result(&d,&v,-EACCES); assert(d.sh.user_gate==1 && !d.sh.user_request.password[0]); step("incorrect password remains at logon");
    tap(DU_KEY_ESC); assert(d.sh.user_choose==2); step("Cancel chooses default profile");
    desk_logon_done(&d); step("default desktop exposed with a full repaint");
    strcpy(d.sh.profile.name,"Alice");
    desk_session_lock(&d); assert(d.sh.user_gate==2); step("screen saver password hook / Lock");
    int vi=wm_v3_window(DESK_V3_OVERLAPPED,-1,200,120,240,160); assert(vi>=0);
    struct desk_client *vc=&d.clients[vi]; struct ciuki_message msg;
    d.v3_lease=fake_lease; vc->v3_lease_wanted=1; vc->v3_visibility=-1;
    desk_v3_reactivate(&d,vi); assert(!d.v3_lease_state);
    v3msg(&msg,DESK_V3_LEASE,16,vc->v3_id,vc->v3_generation);
    desk_put32(msg.data+16,1); desk_put32(msg.data+20,320); desk_put32(msg.data+24,200); desk_put32(msg.data+28,8);
    assert(desk_v3_receive(&d,v3_root,&msg)==-EBUSY && !d.v3_lease_state);
    desk_cursor_update(&d); assert(!d.v3_cursor_hidden);
    step("a background Win32 window cannot lease the display or hide the lock pointer");
    /* Lease reacquisition after unlock is the software-only row_lease case;
     * engine fixtures pin their generation. This request was rejected. */
    vc->v3_lease_wanted=0; d.v3_reactivate_pending=0;
    tap(DU_KEY_ESC); assert(d.sh.user_gate==2 && !d.sh.user_choose); step("Escape cannot bypass lock");
    tap(0x1e); step("lock password masked");
    v.authenticated=1; desk_logon_result(&d,&v,0); assert(!d.sh.user_gate); step("authenticated unlock exposes desktop");
    wm_end();
}
static int grant_suspended;
static unsigned suspended_calls;
static int (*awake_present)(int,int,const struct ciuki_rect *);
static int (*awake_info)(int,struct ciuki_framebuffer_info *);
static int (*awake_accel)(int,const struct ciuki_accel_request *);
static int (*awake_batch)(int,const void *,uint32_t,struct ciuki_batch_reply *);
static int (*awake_fence)(int,uint64_t,uint16_t,uint32_t,struct ciuki_batch_reply *);
static int grant_present(int a,int b,const struct ciuki_rect *r)
{ if(grant_suspended){suspended_calls++;return -EBUSY;} return awake_present(a,b,r); }
static int grant_info(int a,struct ciuki_framebuffer_info *r)
{ if(grant_suspended){suspended_calls++;return -EBUSY;} return awake_info(a,r); }
static int grant_accel(int a,const struct ciuki_accel_request *r)
{ if(grant_suspended){suspended_calls++;return -EBUSY;} return awake_accel(a,r); }
static int grant_batch(int a,const void *b,uint32_t n,struct ciuki_batch_reply *r)
{ if(grant_suspended){suspended_calls++;return -EBUSY;} return awake_batch(a,b,n,r); }
static int grant_fence(int a,uint64_t b,uint16_t c,uint32_t n,struct ciuki_batch_reply *r)
{ if(grant_suspended){suspended_calls++;return -EBUSY;} return awake_fence(a,b,c,n,r); }
static void mock_monitor_grants(void)
{
    grant_suspended=0; suspended_calls=0;
    awake_present=d.ops.present; d.ops.present=grant_present;
    awake_info=d.display_info; if(awake_info)d.display_info=grant_info;
    awake_accel=d.accel; if(awake_accel)d.accel=grant_accel;
    awake_batch=d.batch; if(awake_batch)d.batch=grant_batch;
    awake_fence=d.fence; if(awake_fence)d.fence=grant_fence;
}
static int protected_monitor(int state)
{
    /* Firmware enables scanout before drawing grants resume. Both entry and
     * wake must see the fully presented black frame, including 16 bpp. */
    for (unsigned y=0;y<d.height;y++) for(unsigned x=0;x<d.width;x++) {
        if(pixel_bpp==16){uint16_t pixel;memcpy(&pixel,(uint8_t *)scanout+(size_t)y*d.width*4+x*2,2);assert(!pixel);}
        else assert(!(scanout[(size_t)y*d.width+x]&0xffffff));
    }
    if(state==-1)assert(grant_suspended);
    int e=saver_monitor(state);
    if(!e)grant_suspended=state!=-1;
    return e;
}
static void row_protected_saver(unsigned m)
{
    row_name="g32b protected saver and DPMS"; wm_begin(m,1);
    (void)app_open("files",260,180,60,60);
    d.now_ns=wm_clock+=3000000000ull;
    d.sh.cfg.saver_enabled=1; d.sh.cfg.saver_seconds=1;
    struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=1};
    struct users_view v={.authenticated=1,.flags=USERS_LOCK};
    /* Default and disabled policy never open a password gate. */
    d.sh.users.flags=USERS_LOCK;
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d);
    assert(d.saver_active); desk_input(&d,&motion); assert(!d.sh.user_gate); step("default profile dismisses without password");
    strcpy(d.sh.profile.name,"Alice"); d.sh.users.flags=0;
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d);
    desk_input(&d,&motion); assert(!d.sh.user_gate); step("saver password disabled");
    d.sh.users.flags=USERS_LOCK;
    assert(!desk_saver_start(&d,0)); desk_input(&d,&motion);
    assert(!d.sh.user_gate && !d.saver_active); step("named profile Preview never asks for password");
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d);
    assert(d.saver_active && !d.saver_preview); step("protected idle saver covers applications");
    desk_input(&d,&motion); assert(!d.saver_active && d.sh.user_gate==2); step("idle dismissal opens opaque password gate");
    desk_logon_result(&d,&v,-EACCES); step("wrong saver password stays concealed");
    tap(DU_KEY_ESC); assert(d.sh.user_gate==2 && !d.sh.user_choose); step("Cancel keeps saver session locked");
    desk_logon_result(&d,&v,0); assert(!d.sh.user_gate); step("correct password restores desktop");
    d.screen_control=saver_control; memset(&saver_shared,0,sizeof(saver_shared));
    saver_shared.version=CIUKI_SCREEN_VERSION; saver_shared.size=sizeof(saver_shared);
    saver_shared.sequence=1; saver_shared.command=0xf140; saver_shared.argument=0;
    d.saver_poll=0; desk_saver_tick(&d); assert(d.saver_active && !d.saver_preview);
    desk_input(&d,&motion); assert(d.sh.user_gate==2); step("SC_SCREENSAVE dismissal opens password gate");
    desk_logon_result(&d,&v,0); d.screen_control=NULL;
    d.sh.cfg.saver_enabled=0; d.sh.cfg.monitor_seconds=1;
    mock_monitor_grants(); d.monitor_power=protected_monitor; saver_monitor_error=0;
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d); assert(d.monitor_off);
    saver_monitor_error=-EIO; desk_input(&d,&motion);
    assert(d.monitor_off && d.sh.user_gate==2 && grant_suspended);
    assert(!desk_redraw(&d) && grant_suspended && !suspended_calls);
    /* Reproduce the kernel refusal even if a caller incorrectly clears monitor_off. */
    struct ciuki_rect full={0,0,0,0,d.width,d.height};
    assert(d.ops.present(7,d.output,&full)==-EBUSY); suspended_calls=0;
    /* The frame oracle runs after wake: grants really are unavailable here. */
    saver_monitor_error=0; desk_input(&d,&motion);
    assert(!d.monitor_off && d.sh.user_gate==2 && !grant_suspended && !suspended_calls); step("DPMS wake gates after concealed scanout");
    tap(DU_KEY_ESC); assert(d.sh.user_gate==2); step("Cancel after DPMS remains locked");
    desk_logon_result(&d,&v,0);
    wm_end();
}
static void row_regional(unsigned m)
{
    row_name="regional settings"; wm_begin(m,1);
    struct fake_app *panel=app_open("control",420,300,40,60);
    app_open("ciuknote",200,180,280,120); step("Regional Settings partially covered");
    app_paint(panel,0,0,420,300,0x410u); step("Italian preset selected");
    app_paint(panel,0,0,420,300,0x24u); step("regional tab change");
    app_paint(panel,180,60,180,24,0x409u); step("format field edit");
    app_paint(panel,12,250,390,20,0x25u); step("regional Apply/save status");
    app_paint(panel,12,250,390,20,0x26u); step("regional save failure status");
    wm_end();
}
/* G11 (docs/design/power-policy.md): the power meter appears, its tooltip
 * follows the readings, "Show power meter on taskbar" re-lays out the tray,
 * the scheme menu, and a battery alarm's message window. */
static struct ciuki_power_status row_power_record(unsigned percent, uint32_t ac)
{
    struct ciuki_power_status p={.version=1,.size=sizeof(p),.provider=CIUKI_POWER_PROVIDER_APM,.ownership=CIUKI_POWER_OWNED,
        .ac_online=ac,.lid_open=CIUKI_POWER_UNKNOWN,.battery_count=1};
    p.batteries[0]=(struct ciuki_power_battery){.id=1,.present=1,.unit=CIUKI_POWER_UNIT_PERCENT,.state=ac==1 ? 2u : 1u,
        .design=CIUKI_POWER_UNKNOWN,.full=100,.remaining=percent,.rate=CIUKI_POWER_UNKNOWN,.voltage=CIUKI_POWER_UNKNOWN,.seconds=percent*60u};
    return p;
}
static void row_power(unsigned m)
{
    row_name="power"; wm_begin(m,1);
    (void)app_open("files",320,220,40,50);
    struct ciuki_power_events ev={.version=1,.size=sizeof(ev)};
    struct ciuki_power_status p=row_power_record(80,1);
    assert(!desk_shell_power_update(&d,&p)); desk_shell_power_events(&d,&ev,3); step("meter appears, tray re-laid out");
    struct desk_box bi=desk_shell_tray_icon_box(&d,SH_TRAY_POWER); assert(bi.w);
    pointer_to(bi.x+4,bi.y+4); step("hover the meter");
    turn(700000000ull); assert(d.sh.tooltip==6); step("meter tooltip");
    p=row_power_record(42,0); assert(!desk_shell_power_update(&d,&p)); desk_shell_power_events(&d,&ev,3); step("tooltip text and icon follow the reading");
    snprintf(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),"power_meter=0\n"); desk_shell_power_config(&d); step("meter hidden, tooltip gone");
    d.sh.cfg.extra[0]=0; desk_shell_power_config(&d); step("meter shown again");
    bi=desk_shell_tray_icon_box(&d,SH_TRAY_POWER); click(bi.x+4,bi.y+4,CIUKI_BUTTON_LEFT);
    struct desk_box parts[5]; desk_shell_power_flyout_parts(&d,parts); assert(d.sh.power_open && parts[1].w); step("battery flyout");   /* fx-powerdisp */
    click(parts[1].x+8,parts[1].y+4,CIUKI_BUTTON_LEFT);
    assert(!d.sh.power_open && d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_POWER); step("scheme menu");
    tap(DU_KEY_ESC); step("scheme menu closed");
    pointer_to(300,300);
    p=row_power_record(8,0); assert(!desk_shell_power_update(&d,&p)); desk_shell_power_events(&d,&ev,3);
    assert(!strcmp(d.sh.message_title,"Low Battery Alarm")); step("low battery alarm message");
    wm_end();
}
static void row_browser_clipboard_raster(unsigned m)
{
    row_name="browser clipboard and raster";wm_begin(m,1);
    struct fake_app *browser=app_open("netsurf",400,300,60,70);
    struct fake_app *other=app_open("ciuknote",220,160,300,130);
    (void)other;step("browser partly covered");
    app_paint(browser,8,8,350,24,0x123456);step("system clipboard paste into URL field");
    app_paint(browser,10,60,380,230,0x00aacc);step("large raster decode completes under another window");
    app_paint(browser,20,100,120,40,0x00ee44);step("paste into a page form");
    wm_end();
}
/* G5b rows are appended after G10's saver rows; existing indexes stay stable. */
static void row_dos_clipboard_settings(unsigned m)
{
    row_name="DOS clipboard settings"; wm_begin(m,1);
    struct fake_app *a=app_open("dosbox",320,240,60,60);
    key(0x38,1); tap(DU_KEY_SPACE); key(0x38,0); step("DOS window system menu");
    assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK);
    struct sh_menu *menu=&d.sh.menus[0]; int quick=-1,exclusive=-1;
    for (int i=0;i<menu->count;i++) {
        if (menu->items[i].action==SH_ACT_DOS_QUICKEDIT) quick=i;
        if (menu->items[i].action==SH_ACT_DOS_EXCLUSIVE) exclusive=i;
    }
    assert(quick>=0 && exclusive>quick); menu_item_click(exclusive); step("Exclusive mode command dismisses menu");
    key(0x38,1); tap(DU_KEY_SPACE); key(0x38,0); step("reopen DOS menu");
    menu_item_click(quick); step("QuickEdit command dismisses menu");
    app_close(a); step("DOS settings window closed"); wm_end();
}
static void row_clipboard_owner_display(unsigned m)
{
    row_name="clipboard owner display"; wm_begin(m,1);
    /* Register the accessory only in this row, preserving the existing fuzz
     * catalogue and seeds. The application still uses the production launch. */
    snprintf(d.programs[d.program_count].name,sizeof(d.programs[0].name),"clipbrd");
    snprintf(d.programs[d.program_count].path,sizeof(d.programs[0].path),"/Programs/clipbrd"); d.program_count++;
    struct fake_app *viewer=app_open("clipbrd",320,240,60,60);
    (void)app_open("calc",160,120,240,180); step("viewer partially occluded");
    for (unsigned k=0;k<4;k++) { app_paint(viewer,10,60,280,160,0x192837u+k*0x112233u); step("owner-display bitmap changes in viewer"); }
    desk_focus(&d,viewer->slot); step("owner-display viewer activated");
    desk_move(&d,viewer->slot,100,110); step("viewer moves after owner paint");
    app_paint(viewer,10,60,280,160,0x8a4210); step("owner scroll repaints viewer");
    app_close(viewer); step("owner-display viewer closed"); wm_end();
}
static int row_standby(void) { return 0; }
static void row_power_resume(unsigned m)
{
    row_name="power suspend/resume"; wm_begin(m,1);
    struct fake_app *app=app_open("files",320,220,40,50);
    d.clients[app->slot].dosbox=1; d.sh.power_can_standby=1; d.power_standby=row_standby;
    d.sh.want_standby=1; desk_power_policy_tick(&d);
    assert(d.sh.notification.active); step("DOS suspend notice");
    for (unsigned n=0;n<8 && !d.pbt.standbys;n++) desk_power_policy_tick(&d);
    assert(d.pbt.standbys==1); step("resume repaints the entire desktop");
    wm_end();
}
static int failed_standby(void) { assert(d.sh.user_gate==2); errno=EIO; return -1; }
static void row_resume_password(unsigned m)
{
    row_name="g32b standby password"; wm_begin(m,1);
    d.now_ns=wm_clock+=3000000000ull;
    (void)app_open("files",260,180,60,60);
    d.sh.power_can_standby=1; d.power_standby=row_standby;
    d.sh.power_cfg.password=1; /* independent of USERS_LOCK */
    for (unsigned trial=0;trial<5;trial++) {
        strcpy(d.sh.profile.name,trial==0 ? "" : "Alice");
        d.sh.power_cfg.password=trial!=2;
        d.power_standby=trial==3 ? failed_standby : trial==4 ? NULL : row_standby;
        if (trial==1) {
            mock_monitor_grants(); d.monitor_power=protected_monitor; saver_monitor_error=0;
            d.sh.cfg.monitor_seconds=1; d.saver_idle=d.now_ns-2000000000ull;
            desk_saver_tick(&d); assert(d.monitor_off && grant_suspended);
            d.sh.cfg.monitor_seconds=0;
        }
        unsigned n=d.pbt.standbys; d.sh.want_standby=1;
        for (unsigned tick=0;tick<20 && d.pbt.standbys==n;tick++) desk_power_policy_tick(&d);
        assert(d.pbt.standbys==n+1);
        assert(d.sh.user_gate==(trial==1 || trial==3 ? 2 : 0));
        if (trial==1) {
            struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=1};
            desk_input(&d,&motion); assert(!d.monitor_off && d.sh.user_gate==2 && !grant_suspended && !suspended_calls);
            step("successful standby resume conceals named profile, including an off monitor");
            tap(DU_KEY_ESC); assert(d.sh.user_gate==2); step("resume Cancel remains locked");
            struct users_view v={.authenticated=1}; desk_logon_result(&d,&v,0);
        } else if (trial==3) {
            assert(d.pbt.standby_error==EIO);
            step("device recovery failure after sleep retains password gate");
            tap(DU_KEY_ESC); assert(d.sh.user_gate==2);
            struct users_view v={.authenticated=1}; desk_logon_result(&d,&v,0);
        } else step(trial==0 ? "default profile resume has no password" : trial==2 ? "resume password disabled" : "locally refused standby removes only prepared gate");
        d.sh.notification.active=0;
        for (unsigned tick=0;tick<4;tick++) desk_power_policy_tick(&d);
    }
    /* The cached firmware resume notification is also a gate entry point. */
    struct ciuki_power_events e={.version=CIUKI_POWER_EVENTS_VERSION,.size=sizeof(e),.resumes=1};
    strcpy(d.sh.profile.name,"Alice"); d.sh.power_cfg.password=1;
    desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY);
    assert(!d.sh.user_gate); e.resumes++;
    desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY);
    assert(d.sh.user_gate==2); step("resume counter notification opens the same gate");
    struct users_view v={.authenticated=1}; desk_logon_result(&d,&v,0);
    desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY); assert(!d.sh.user_gate);
    d.sh.power_cfg.password=0; e.resumes++;
    desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY); assert(!d.sh.user_gate);
    d.sh.power_cfg.password=1; d.sh.profile.name[0]=0; e.resumes++;
    desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY); assert(!d.sh.user_gate);
    step("unchanged counters, disabled option and default profile do not lock");
    wm_end();
}
/* --- sec-user-04: a LOGON session's protected saver and Stand by reach the
 * trusted gate (SESSION_EVENT SAVER/STANDBY to LOGON) before the desktop is
 * restored or the firmware sleeps; a failure keeps the saver or refuses Stand
 * by; preferences and a password-less owner never produce a false lock. --- */
#include "../../../apps/logon/logon_proto.h"
#include "session_prefs.h"
static unsigned lock_notices[16], lock_count, lock_flags, lock_standbys;
static int lock_error, lock_dpms;
static int lock_secure(struct desktop *dd, unsigned notice, unsigned *flags)
{
    (void)dd;
    if (notice==LGN_NOTICE_SAVER) assert(d.saver_active || (lock_dpms && !d.monitor_off));   /* still concealed */
    if (lock_count<16) lock_notices[lock_count]=notice;
    lock_count++;
    if (flags) *flags=lock_flags;
    return lock_error;
}
static int lock_standby(void) { assert(lock_count && lock_notices[0]==LGN_NOTICE_STANDBY && (lock_flags&(LGN_EVENT_LOCKED|LGN_EVENT_BLANK))); lock_standbys++; return 0; }
static void lock_reset(unsigned flags, int error) { lock_count=0; lock_flags=flags; lock_error=error; }
static void row_logon_locks(unsigned m)
{
    row_name="sec-user-04 LOGON saver and resume locks"; wm_begin(m,1);
    (void)app_open("files",260,180,60,60);
    d.now_ns=wm_clock+=3000000000ull;
    d.logon_session=1; d.session_secure=lock_secure; strcpy(d.sh.profile.name,"Alice");
    struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=1};
    d.sh.cfg.saver_enabled=1; d.sh.cfg.saver_seconds=1;
    lock_reset(LGN_EVENT_LOCKED,0);
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d); assert(d.saver_active && !d.saver_preview);
    desk_input(&d,&motion);
    assert(!d.saver_active && !d.sh.user_gate && lock_count==1 && lock_notices[0]==LGN_NOTICE_SAVER);
    step("protected saver dismissal asks LOGON for the trusted gate first");
    lock_reset(0,-ESRCH);
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d); assert(d.saver_active);
    desk_input(&d,&motion); assert(d.saver_active && lock_count==1);
    step("LOGON unreachable: the saver keeps concealing");
    lock_reset(LGN_EVENT_LOCKED,0); desk_input(&d,&motion); assert(!d.saver_active && lock_count==1);
    step("next input retries and dismisses after the gate");
    lock_reset(LGN_EVENT_BLANK,0);
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d); desk_input(&d,&motion);
    assert(!d.saver_active && lock_count==1 && !d.sh.notification.active);
    step("a password-less owner: no false lock, no guidance");
    assert(!desk_secure_store(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),DESK_SECURE_SAVER,0));
    lock_reset(LGN_EVENT_LOCKED,0);
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d); desk_input(&d,&motion);
    assert(!d.saver_active && !lock_count);
    assert(!desk_saver_start(&d,0)); desk_input(&d,&motion); assert(!lock_count);
    step("saver protection off and Preview never lock");
    assert(!desk_secure_store(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),DESK_SECURE_SAVER,1));
    d.sh.cfg.saver_enabled=0;
    /* DPMS: the monitor wakes first (black frame), then the gate; a failure
     * keeps a blank concealment instead of the desktop. */
    d.monitor_power=saver_monitor; saver_monitor_error=0; d.sh.cfg.monitor_seconds=1; lock_dpms=1;
    d.saver_idle=d.now_ns-2000000000ull; desk_saver_tick(&d); assert(d.monitor_off && !d.saver_active);
    d.sh.cfg.monitor_seconds=0;
    lock_reset(0,-ESRCH); desk_input(&d,&motion);
    assert(!d.monitor_off && d.saver_active && !d.saver_kind && lock_count==1);
    step("DPMS wake with LOGON unreachable keeps a blank concealment");
    lock_reset(LGN_EVENT_LOCKED,0); desk_input(&d,&motion); assert(!d.saver_active && lock_count==1);
    step("the next input passes the gate, then the desktop returns");
    lock_dpms=0;
    /* Stand by: armed (LOCKED) before the call; pending waits; failures refuse. */
    d.sh.power_can_standby=1; d.power_standby=lock_standby; lock_standbys=0;
    lock_reset(0,0); unsigned n=d.pbt.standbys; d.sh.want_standby=1;
    for (unsigned tick=0;tick<30;tick++) desk_power_policy_tick(&d);
    assert(d.pbt.standbys==n && !lock_standbys && lock_count>1 && lock_notices[0]==LGN_NOTICE_STANDBY && lock_notices[1]==LGN_NOTICE_QUERY);
    lock_flags=LGN_EVENT_LOCKED;
    for (unsigned tick=0;tick<10 && d.pbt.standbys==n;tick++) desk_power_policy_tick(&d);
    assert(d.pbt.standbys==n+1 && lock_standbys==1 && !d.pbt.standby_error && !d.resume_arming);
    step("Stand by waits for LOGON's gate, then sleeps");
    d.sh.notification.active=0; for (unsigned tick=0;tick<4;tick++) desk_power_policy_tick(&d);
    lock_reset(0,-EIO); n=d.pbt.standbys; d.sh.want_standby=1;
    for (unsigned tick=0;tick<20 && d.pbt.standbys==n;tick++) desk_power_policy_tick(&d);
    assert(d.pbt.standbys==n+1 && lock_standbys==1 && d.pbt.standby_error==EIO);
    step("a gate that cannot be raised refuses Stand by");
    d.sh.notification.active=0; for (unsigned tick=0;tick<4;tick++) desk_power_policy_tick(&d);
    lock_reset(0,0); n=d.pbt.standbys; d.sh.want_standby=1;
    for (unsigned tick=0;tick<40 && d.pbt.standbys==n;tick++) { d.now_ns+=200000000ull; desk_power_policy_tick(&d); }
    assert(d.pbt.standbys==n+1 && lock_standbys==1 && d.pbt.standby_error==ETIMEDOUT);
    step("the bounded wait expires: Stand by refused");
    d.sh.notification.active=0; for (unsigned tick=0;tick<4;tick++) desk_power_policy_tick(&d);
    assert(!desk_secure_store(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),DESK_SECURE_RESUME,0));
    lock_reset(0,0); n=d.pbt.standbys; d.sh.want_standby=1; d.power_standby=row_standby;
    for (unsigned tick=0;tick<20 && d.pbt.standbys==n;tick++) desk_power_policy_tick(&d);
    assert(d.pbt.standbys==n+1 && !lock_count && !d.pbt.standby_error);
    step("resume protection off: Stand by without the gate");
    assert(!desk_secure_store(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),DESK_SECURE_RESUME,1));
    /* A firmware resume the desktop did not arm locks at once. */
    d.sh.notification.active=0; for (unsigned tick=0;tick<4;tick++) desk_power_policy_tick(&d);
    struct ciuki_power_events e={.version=CIUKI_POWER_EVENTS_VERSION,.size=sizeof(e),.resumes=1};
    lock_reset(LGN_EVENT_LOCKED,0); d.sh.power_events_valid=0;
    desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY); assert(!lock_count);
    e.resumes++; desk_shell_power_events(&d,&e,CIUKI_POWER_CAN_STANDBY);
    assert(lock_count==1 && lock_notices[0]==LGN_NOTICE_STANDBY && !d.sh.user_gate);
    step("an unarmed firmware resume locks through LOGON");
    d.logon_session=0; d.session_secure=NULL; d.sh.profile.name[0]=0; d.sh.power_cfg.password=0;
    static int reported;
    if (!reported++) puts("PASS sec-user-04 LOGON saver/resume locks: gate before the saver or DPMS returns, fail-closed concealment, "
                          "Stand by armed (bounded wait, refusals), preferences, blank owner, unarmed firmware resume");
    wm_end();
}
/* --- end sec-user-04 --- */
/* G22B, appended after every existing scenario. Render the actual Volume
 * Control client, send only its toolkit damage, then compare each presenter. */
static struct ciuki_mixer_line wm_lines[2][CIUKI_MIXER_TREBLE+1];   /* fx-bc-mm: line 6 is the microphone boost; fx-mmfm: 7-8 bass and treble */
static int wm_master_get(void *ctx,struct ciuki_mixer_master *out)
{ (void)ctx; *out=(struct ciuki_mixer_master){.version=1,.size=32,.left=50,.right=50}; return 0; }
static int wm_line_get(void *ctx,struct ciuki_mixer_line *out)
{ (void)ctx; *out=wm_lines[out->recording][out->line]; return 0; }
static int wm_line_set(void *ctx,const struct ciuki_mixer_line *in)
{
    (void)ctx; wm_lines[in->recording][in->line]=*in;
    wm_lines[in->recording][in->line].available=1;
    if (in->recording && in->selected) wm_lines[1][9-in->line].selected=0;
    return 0;
}
static void wm_toolkit_damage(struct fake_app *a,struct du_ui *u)
{
    if (!u->dirty) return;
    du_render(u);
    for (unsigned i=0;i<u->frame_count;i++) {
        struct du_rect r=u->frames[i]; struct ciuki_message message;
        shell_message(&message,DESK_DAMAGE,24);
        desk_put32(message.data+4,(unsigned)r.x); desk_put32(message.data+8,(unsigned)r.y);
        desk_put32(message.data+12,(unsigned)r.w); desk_put32(message.data+16,(unsigned)r.h);
        wm_send(a,&message);
    }
}
static void row_multimedia(unsigned m)
{
    row_name="G22B multimedia controls"; wm_begin(m,1);
    struct fake_app *a=app_open("mixer",MIXER_W,MIXER_H,20,50);
    static struct du_ui ui; static struct mixer_app app;
    memset(&app,0,sizeof(app));
    for (unsigned rec=0;rec<2;rec++) for (unsigned i=1;i<=5;i++)
        wm_lines[rec][i]=(struct ciuki_mixer_line){.version=1,.size=sizeof(struct ciuki_mixer_line),
            .line=i,.recording=rec,.left=75,.right=75,.available=!rec || i>=4};
    struct mixer_backend backend={.get=wm_master_get,.line_get=wm_line_get,.line_set=wm_line_set};
    struct desk_client *client=&d.clients[a->slot];
    du_init(&ui,(uint32_t *)client->pixels,(int)client->info.width,(int)client->info.height);
    mixer_attach(&app,&ui,&backend); wm_toolkit_damage(a,&ui); step("playback columns");
    struct fake_app *cover=app_open("ciuknote",240,140,200,140); step("columns partly covered");
    struct du_event event={.type=DU_EV_ACTIVATE,.id=MX_LINE_BASE+12};
    mixer_event(&ui,&event,&app); wm_toolkit_damage(a,&ui); step("Wave mute changes under another window");
    event.id=MX_MODE; mixer_event(&ui,&event,&app); wm_toolkit_damage(a,&ui); step("recording view swaps controls");
    event.id=MX_LINE_BASE+42; mixer_event(&ui,&event,&app); wm_toolkit_damage(a,&ui); step("Line input selected");
    desk_move(&d,cover->slot,430,270); step("changed columns uncovered");
    event.id=MX_MODE; mixer_event(&ui,&event,&app); wm_toolkit_damage(a,&ui); step("playback view restored");
    struct fake_app *cd=app_open("ciuknote",400,280,180,80);
    app_title(cd,"CD Player - saved disc names"); app_paint(cd,12,44,350,180,0xcd); step("disc names loaded or saved");
    struct fake_app *control=app_open("control",400,280,60,120);
    app_paint(control,150,240,200,18,0x4242); step("Multimedia CD volume changes");
    wm_end();
}
static void row_run(unsigned m)
{
    row_name="G9 Run dialog"; wm_begin(m,1);
    win_chord(0x13); int run=d.focus; assert(run>=0 && d.sh.run); step("Run via Win+R");
    struct desk_run_history *h=calloc(1,sizeof(*h)); assert(h);
    for (unsigned k=0;k<26;k++) { h->order[k]=(char)('a'+k); snprintf(h->commands[k],DESK_RUN_MAX,"command%u",k); }
    desk_run_history_ready(&d,h); free(h); assert(!strcmp(d.sh.run_text,"command0")); step("MRU arrives; latest selected");
    tap(DU_KEY_F4); assert(d.sh.run->dropdown); step("history dropdown opens");
    for (unsigned k=0;k<10;k++) tap(DU_KEY_DOWN);
    assert(!strcmp(d.sh.run_text,"command10") && d.sh.run->top>0); step("history scrolls beyond eight visible rows");
    tap(DU_KEY_ESC); assert(!d.sh.run->dropdown); step("dropdown closes without closing Run");
    tap(0x2d); assert(!strcmp(d.sh.run_text,"x")); step("typing replaces selected history");
    tap(DU_KEY_HOME); tap(0x1e); assert(!strcmp(d.sh.run_text,"ax")); step("Run inserts at caret");
    tap(DU_KEY_END); tap(DU_KEY_BACKSPACE); tap(DU_KEY_HOME); tap(DU_KEY_DELETE); assert(!d.sh.run_length); step("Run caret navigation and forward/backward delete");
    key(0x1d,1); tap(0x1e); key(0x1d,0); tap(DU_KEY_BACKSPACE); assert(!d.sh.run_length); step("Ctrl+A and delete");
    struct desk_box c=desk_content(&d.clients[run]);
    click(c.x+c.w-22,c.y+62,CIUKI_BUTTON_LEFT); assert(d.sh.run->dropdown); step("mouse opens dropdown");
    click(c.x+80,c.y+82,CIUKI_BUTTON_LEFT); assert(!d.sh.run->dropdown && d.sh.run_length); step("mouse selects history");
    tap(DU_KEY_TAB); tap(DU_KEY_TAB); tap(DU_KEY_TAB); assert(d.sh.run->focus==3); step("Browse keyboard focus");
    char previous[DESK_RUN_MAX]; strcpy(previous,d.sh.run_text);
    struct desk_box run_frame=d.clients[run].frame; char run_title[sizeof(d.clients[run].title)]; strcpy(run_title,d.clients[run].title);
    tap(DU_KEY_ENTER); assert(d.sh.run->browser && d.sh.run->browse_pending);
    assert(!strcmp(d.sh.run->browser->dialog.items[3].text,"C:\\Programs"));
    step("Browse opens without directory I/O");
    {   /* fx-owned-dialogs-2: Browse is a separate window owned by Run (GetOpenFileName with Run as hwndOwner) */
        int browse=d.focus; assert(browse>=0 && browse!=run && d.clients[browse].internal==DESK_INTERNAL_RUN_BROWSE);
        assert(d.clients[browse].owner_id==d.clients[run].window_id && desk_modal_target(&d,run)==browse);
        assert(!strcmp(d.clients[browse].title,"Browse") && !strcmp(d.clients[run].title,run_title));
        assert(!memcmp(&d.clients[run].frame,&run_frame,sizeof(run_frame)) && !desk_task_visible(&d.clients[browse]));
        struct desk_box work=desk_work_area(&d), b=d.clients[browse].frame;
        assert(b.x>=work.x && b.y>=work.y && b.x+b.w<=work.x+work.w && b.y+b.h<=work.y+work.h);
        desk_focus(&d,run); assert(d.focus==browse); step("Browse is a window owned by Run; Run keeps its place and title");
    }
    struct du_file_entry entries[2]={{.name="folder",.directory=1},{.name="game.exe",.directory=0}};
    d.sh.run->browse_pending=0;
    desk_run_browse_ready(&d,"/Programs",entries,2,0); step("Browse directory snapshot arrives");
    tap(DU_KEY_ESC); assert(!d.sh.run->browser && !strcmp(previous,d.sh.run_text)); step("Browse Cancel preserves command");
    assert(d.focus==run && desk_modal_target(&d,run)==run); step("Run is active again after Browse");
    key(0x38,1); tap(0x30); key(0x38,0); assert(d.sh.run->browser); step("Alt+B reopens Browse");
    d.sh.run->browse_pending=0; desk_run_browse_ready(&d,"/Programs",entries,2,0); step("Browse populated");
    key(0x2a,1); tap(DU_KEY_TAB); key(0x2a,0); tap(DU_KEY_ENTER);
    assert(d.sh.run->browse_pending && !strcmp(d.sh.run->browse_path,"/Programs/folder")); step("Browse navigates a directory");
    d.sh.run->browse_pending=0; desk_run_browse_ready(&d,"/Programs/folder",entries+1,1,0); step("nested directory snapshot arrives");
    /* A real filename is entered through the shared dialog's focused name edit. */
    tap(0x22); tap(0x1e); tap(0x32); tap(0x12); tap(0x34); tap(0x12); tap(0x2d); tap(0x12);
    tap(DU_KEY_ENTER); assert(!d.sh.run->browser && !strcmp(d.sh.run_text,"\"C:\\Programs\\folder\\game.exe\"")); step("Browse inserts a quoted path");
    key(0x38,1); tap(0x30); key(0x38,0); assert(d.sh.run->browser); step("Browse for a drive path");
    struct du_ui *browser=d.sh.run->browser;
    du_set_text(&browser->dialog.items[browser->dialog.focus],"D:\\Games\\game.exe");
    tap(DU_KEY_ENTER); assert(!d.sh.run->browser && !strcmp(d.sh.run_text,"\"D:\\Games\\game.exe\"")); step("Browse preserves an absolute drive path");
    tap(DU_KEY_ENTER); assert(d.sh.run->busy && !strcmp(d.sh.want_run,d.sh.run_text)); step("Run dispatches command");
    desk_run_result(&d,d.sh.want_run,-ENOENT); assert(d.sh.run && !d.sh.run->busy); step("missing program error retains command");
    desk_request_close(&d,d.focus); step("error dismissed");
    /* fx-doslongpath round 2: a command refused for its MS-DOS folder keeps
     * Run ready with the command and shows the given reason. */
    desk_focus(&d,run); tap(DU_KEY_ENTER); assert(d.sh.run->busy); step("Run dispatches command again");
    desk_run_result_text(&d,d.sh.want_run,"MS-DOS folder over 66 characters");
    assert(d.sh.run && !d.sh.run->busy && !strcmp(d.sh.run_text,d.sh.want_run) &&
           !strcmp(d.sh.message_text,"MS-DOS folder over 66 characters")); step("folder refusal retains command and shows its reason");
    desk_request_close(&d,d.focus); step("reason dismissed");
    desk_focus(&d,run); desk_run_result(&d,d.sh.run_text,0); assert(!d.sh.run); step("accepted command closes Run");
    wm_end();
}
static int help_v3_request(int peer,int window,const char *argument)
{
    v3_root=peer; struct desk_client *c=&d.clients[window]; struct ciuki_message msg;
    unsigned n=(unsigned)strlen(argument);
    v3msg(&msg,DESK_LAUNCH,n+4,c->v3_id,c->v3_generation);
    desk_put32(msg.data+16,n); memcpy(msg.data+20,argument,n);
    return desk_v3_receive(&d,peer,&msg);
}
static unsigned help_messages(const struct desk_client *c)
{
    unsigned count=0;
    for (unsigned i=0;i<c->tx_count;i++) {
        struct desk_packet p; assert(desk_parse(&c->tx[(c->tx_head+i)%DESK_TX_MAX],0,NULL,&p));
        count+=p.opcode==DESK_LAUNCH;
    }
    return count;
}
static void row_help(unsigned m)
{
    row_name="Help reuse, topic links and troubleshooter"; wm_begin(m,1);
    snprintf(d.programs[d.program_count].name,sizeof(d.programs[0].name),"help");
    snprintf(d.programs[d.program_count].path,sizeof(d.programs[0].path),"/Programs/help"); d.program_count++;
    struct fake_app *help=app_open("help",400,280,80,90);
    (void)app_open("files",240,150,380,230); step("Help partly covered");
    struct desk_client *c=&d.clients[help->slot];
    desk_minimize(&d,help->slot); for (unsigned k=0;k<8;k++) turn(25000000ull); step("Help minimised");
    uint32_t id=c->window_id;
    assert(desk_task_launch(&d,"help","topic:nosound")==(int)c->pid);
    assert(!c->minimized && c->window_id==id && d.focus==help->slot);
    unsigned forwarded=0;
    for (unsigned i=0;i<c->tx_count;i++) {
        struct desk_packet p; assert(desk_parse(&c->tx[(c->tx_head+i)%DESK_TX_MAX],0,NULL,&p));
        if (p.opcode==DESK_LAUNCH) { assert(!strcmp(p.title,"help") && !strcmp(p.argument,"topic:nosound")); forwarded++; }
    }
    assert(forwarded==1); step("Help request restores and reuses its window");
    app_paint(help,215,24,180,160,0xa151); step("related topic changes text and link pane");
    app_paint(help,215,24,180,240,0xb261); step("troubleshooter question and choices");
    app_paint(help,215,24,180,240,0xc371); step("Next changes the question");
    app_paint(help,215,24,180,240,0xd481); step("Back restores a question");
    app_paint(help,215,24,180,240,0xe591); step("Cancel restores topic and links");
    int first=wm_v3_window(DESK_V3_OVERLAPPED,-1,350,60,180,100),first_peer=v3_root;
    assert(first>=0);
    v3_root=-1; v3_peer(take_fd()); d.clients[v3_root].pid=88;
    int second=wm_v3_window(DESK_V3_OVERLAPPED,-1,370,220,180,100),second_peer=v3_root;
    assert(second>=0 && first_peer!=second_peer);
    unsigned messages=help_messages(c);
    assert(!help_v3_request(first_peer,first,"hlp:1:42:8:/one.hlp"));
    assert(!help_v3_request(second_peer,second,"chm:15:42:8:/two.chm"));
    assert(help_messages(c)==messages+2);
    assert(!help_v3_request(first_peer,first,"hlp:2:0:0:"));
    assert(help_messages(c)==messages+2); /* another caller still uses Help */
    assert(!help_v3_request(second_peer,second,"chm:18:0:0:"));
    assert(help_messages(c)==messages+3);
    assert(help_v3_request(second_peer,second,"--test=help")==-EPERM && help_messages(c)==messages+3);
    step("v3 callers share Help, last quit closes, other launch arguments refused");
    wm_end();
}
static void row_g26b_network_ui(unsigned mode)
{
    row_name="G26B browser and Internet transitions";wm_begin(mode,1);
    struct fake_app *browser=app_open("netsurf",320,220,70,50);step("browser before blank target");
    struct fake_app *blank=app_open("netsurf",300,200,190,120);step("blank target window");
    app_paint(blank,0,0,300,200,0x745b22);step("blank target first content");
    app_paint(browser,40,40,240,140,0x234678);step("download progress opens");
    app_paint(browser,54,120,200,14,0x987612);step("download progress changes");
    app_paint(browser,40,40,240,140,0x473892);step("download cancelled dialog closes");
    struct fake_app *panel=app_open("control",320,220,260,30);step("Internet Properties General");
    for(unsigned tab=1;tab<5;tab++) { app_paint(panel,12,30,290,160,0x456000+tab);step("Internet Properties page switch"); }
    app_paint(panel,10,185,290,16,0x1243);step("history clear status");
    app_paint(browser,0,32,320,160,0x2456);step("history or bookmarks refresh after another process");
    app_paint(blank,20,40,160,32,0x5346);step("JavaScript document mutation paints");
    wm_end();
}
static unsigned access_tones[ACC_TONES];
static void access_tone_seen(struct desktop *dd, unsigned tone) { (void)dd; assert(tone<ACC_TONES); access_tones[tone]++; }
static void access_settings(void) { desk_access_settings_changed(&d); }
static void high_contrast_notice(int peer,int on)
{
    struct desk_client *c=&d.clients[peer]; unsigned count=0;
    for(unsigned k=0;k<c->tx_count;k++) {
        struct desk_packet state;
        assert(desk_parse(&c->tx[(c->tx_head+k)%DESK_TX_MAX],0,NULL,&state));
        if(state.opcode==DESK_V3_CONTRAST) {
            assert(!!(state.flags&ACC_ON)==on && state.flags==d.sh.cfg.access.contrast);
            count++;
        }
    }
    assert(count==1 && d.sh.want_save);
}
static void row_access(unsigned m)
{
    /* G25: the screen-changing events of the accessibility features: the tray status indicator (StickyKeys latch and
     * lock, MouseKeys button, FilterKeys stopwatch), the hot-key confirmation window, the SoundSentry flash
     * (title bar, window, desktop), high contrast (a theme change), the pointer schemes and the Magnifier panel
     * (pointer motion, damage in and beside its source, a window dragged through it, panel flipping edges). */
    row_name="accessibility"; wm_begin(m,1);
    d.sound_tone=access_tone_seen; memset(access_tones,0,sizeof(access_tones));
    struct fake_app *a=app_open("files",300,200,120,70); step("window");
    /* Shift five times: StickyKeys on, indicator appears in the tray, a confirmation window opens. */
    for (unsigned k=0;k<5;k++) { tap(0x2a); step("shift"); }
    assert(access_feature_on(&d.acc.eng,ACC_F_STICKY) && d.acc.shown_visible && d.sh.confirm==SH_CONFIRM_ACCESS+ACC_F_STICKY);
    assert(access_tones[ACC_TONE_SIREN_UP]==1);
    step("StickyKeys confirmation");
    tap(DU_KEY_ENTER); step("kept");
    assert(access_feature_on(&d.acc.eng,ACC_F_STICKY) && !d.sh.confirm);
    tap(0x1d); step("Ctrl latched"); tap(0x1d); step("Ctrl locked"); assert(d.acc.eng.locked);
    tap(0x2a); step("Shift latched"); tap(0x1e); step("Shift released by a key");
    tap(0x1d); step("Ctrl unlocked");
    /* The dialog declined: the feature goes off again and the indicator leaves the tray. */
    access_set_locks(&d.acc.eng,0,0,0);
    for (unsigned k=0;k<5;k++) { tap(0x36); step("shift"); }
    assert(!access_feature_on(&d.acc.eng,ACC_F_STICKY));
    for (unsigned k=0;k<5;k++) { tap(0x36); step("shift"); }
    assert(access_feature_on(&d.acc.eng,ACC_F_STICKY) && d.sh.confirm);
    tap(DU_KEY_ESC); step("declined"); assert(!access_feature_on(&d.acc.eng,ACC_F_STICKY) && !d.acc.shown_visible);
    /* MouseKeys: the hot key, the keypad moves the pointer, a drag holds the button (indicator state). */
    key(0x38,1); key(0x2a,1); key(0x45,1); key(0x45,0); key(0x2a,0); key(0x38,0); step("MouseKeys hot key");
    assert(access_feature_on(&d.acc.eng,ACC_F_MOUSE) && d.sh.confirm); tap(DU_KEY_ENTER); step("MouseKeys kept");
    int px=d.mouse_x, py=d.mouse_y;
    key(0x50,1); step("keypad down: one pixel"); for (unsigned k=0;k<40;k++) step("held"); key(0x50,0);
    assert(d.mouse_y>py && d.mouse_x==px);
    key(0x52,1); step("button held"); key(0x52,0); key(0x53,1); step("button released"); key(0x53,0);
    key(0x4a,1); key(0x4a,0); step("right button selected");
    d.sh.cfg.access.mouse&=~ACC_ON; access_settings(); step("MouseKeys off");
    /* FilterKeys stopwatch in the tray. */
    d.sh.cfg.access.filter|=ACC_ON; access_settings(); step("FilterKeys on");
    d.sh.cfg.access.filter&=~ACC_ON; access_settings(); step("FilterKeys off");
    /* SoundSentry: flash the title bar, the window, the desktop; the flash ends by itself. */
    d.sh.cfg.access.sentry|=ACC_ON; d.sh.cfg.access.show_sounds=1;
    for (unsigned effect=ACC_SS_TITLE;effect<=ACC_SS_DISPLAY;effect++) {
        d.sh.cfg.access.sentry_effect=effect; access_settings();
        desk_sound(&d,SOUND_ERROR); assert(d.acc.flash_active); step("flash");
        turn(100000000ull); step("flash still on");
        turn(200000000ull); desk_access_tick(&d); step("flash over"); assert(!d.acc.flash_active);
    }
    /* A background program's caption/window, never the foreground program.
     * Stale HWNDs and full-screen DOS are not desktop-compositor targets. */
    struct fake_app *background=app_open("ciuknote",240,150,30,120); step("source window");
    int source=d.focus;
    assert(source>=0);
    struct desk_client *sc=&d.clients[source];
    sc->v3_win32_hwnd=0x7711;
    struct ciuki_sound_event se={.version=1,.size=sizeof(se),.pid=sc->pid,
        .window=0x7711,.kind=CIUKI_SOUND_PLAYSOUND,.flags=CIUKI_SOUND_HWND};
    (void)background;
    for (unsigned effect=ACC_SS_TITLE;effect<=ACC_SS_DISPLAY;effect++) {
        d.sh.cfg.access.sentry_effect=effect;
        desk_focus(&d,a->slot);
        desk_access_program_sound(&d,&se); assert(d.acc.flash_active);
        if (effect==ACC_SS_TITLE) assert(d.acc.flash.x==sc->frame.x && d.acc.flash.h==DESK_TITLE);
        if (effect==ACC_SS_WINDOW) assert(!memcmp(&d.acc.flash,&sc->frame,sizeof(sc->frame)));
        if (effect==ACC_SS_DISPLAY) assert(d.acc.flash.w==(int)d.width && d.acc.flash.h==(int)d.height);
        assert(strstr(d.sh.notification.text,"is playing a sound."));
        uint64_t until=d.acc.flash_until;
        desk_access_program_sound(&d,&se); assert(d.acc.flash_until==until);
        step("program sound target"); turn(300000000ull); desk_access_tick(&d); step("program sound ended");
    }
    d.sh.cfg.access.sentry_effect=ACC_SS_TITLE;
    /* A native stream with no explicit window resolves only within its PID. */
    se.window=0; se.flags=0; se.kind=CIUKI_SOUND_NATIVE;
    desk_access_program_sound(&d,&se); assert(d.acc.flash_active && d.acc.flash.x==sc->frame.x);
    step("native process sound"); turn(300000000ull); desk_access_tick(&d); step("native sound ended");
    se.flags=CIUKI_SOUND_HWND; se.kind=CIUKI_SOUND_PLAYSOUND;
    se.window=0xdead; desk_access_program_sound(&d,&se); assert(!d.acc.flash_active);
    se.window=0x7711; se.flags|=CIUKI_SOUND_FULLSCREEN;
    desk_access_program_sound(&d,&se); assert(!d.acc.flash_active);
    desk_focus(&d,source);
    d.sh.cfg.access.sentry&=~ACC_ON; d.sh.cfg.access.show_sounds=0; access_settings();
    /* High contrast by its hot key, and back. */
    int fd=127; while(fd>=0 && !fake_fd_free(fd)) fd--; assert(fd>=0);
    fake_channel(fd); int observer=desk_add_client(&d,fd); assert(observer>=0);
    struct ciuki_message hello; desk_v3_message(&hello,DESK_HELLO,0,0,0,0); hello.sender_pid=4242;
    assert(!desk_v3_receive(&d,observer,&hello));
    d.clients[observer].tx_head=d.clients[observer].tx_count=0;
    key(0x38,1); key(0x2a,1); key(0x137,1); key(0x137,0); key(0x2a,0); key(0x38,0); high_contrast_notice(observer,1); step("High Contrast hot key");
    assert(access_feature_on(&d.acc.eng,ACC_F_CONTRAST) && !strcmp(desk_theme->name,"High Contrast Black"));
    tap(DU_KEY_ENTER); step("High Contrast kept");
    d.sh.cfg.access.contrast|=ACC_ON; strcpy(d.sh.cfg.access.scheme,"High Contrast White"); access_settings(); step("another scheme");
    key(0x38,1); key(0x2a,1); key(0x137,1); key(0x137,0); key(0x2a,0); key(0x38,0); high_contrast_notice(observer,0); desk_drop_client(&d,observer); step("High Contrast off");
    assert(!access_feature_on(&d.acc.eng,ACC_F_CONTRAST) && desk_theme==desk_theme_named(d.sh.cfg.theme));
    /* Pointer schemes. */
    for (unsigned scheme=1;scheme<ACC_POINTERS;scheme++) { d.sh.cfg.access.pointer=scheme; access_settings(); pointer_to(300,200+(int)scheme*20); step("pointer scheme"); }
    d.sh.cfg.access.pointer=0; access_settings(); step("standard pointer");
    /* Magnifier. */
    d.sh.cfg.access.mag_on=1; d.sh.cfg.access.mag_level=3; access_settings();
    pointer_to(320,300); step("Magnifier on"); assert(d.acc.mag_shown);
    pointer_to(330,310); step("pointer moves"); pointer_to(500,450); step("pointer moves more");
    app_paint(a,10,10,120,60,a->salt+7); step("damage under the source");
    app_paint(a,10,100,50,30,a->salt+9); step("damage beside the source");
    desk_move(&d,a->slot,300,120); step("window moved through the source");
    pointer_to(320,60); step("pointer near the panel: the panel flips edge"); pointer_to(320,440); step("and back");
    d.sh.cfg.access.mag_level=9; access_settings(); step("level 9");
    d.sh.cfg.access.mag_invert=1; access_settings(); step("inverted");
    d.sh.cfg.access.mag_dock=ACC_DOCK_BOTTOM; d.sh.cfg.access.mag_percent=40; access_settings(); step("docked at the bottom, taller");
    key(0x15b,1); key(0x148,1); key(0x148,0); key(0x15b,0); step("Win+Up"); (void)0;
    d.sh.cfg.access.mag_follow=ACC_MAG_FOCUS; access_settings(); desk_focus(&d,a->slot); step("follows the focus");
    /* fx-os-textaccess: a native long document drives the real producer,
     * protocol and compositor while its frame stays fixed. */
    a->hung=0;app_answer_pings();
    d.sh.cfg.access.mag_follow=ACC_MAG_TEXT; d.sh.cfg.access.mag_percent=20;
    access_settings();desk_move(&d,a->slot,120,200);desk_focus(&d,a->slot);step("text tracking enabled");
    static uint32_t note_pixels[300*200];struct du_ui note;struct du_textarea ta;
    du_init(&note,note_pixels,300,200);assert(!du_ta_init(&ta,4096));
    struct du_widget *edit=du_add(&note,DU_TEXTAREA,1,(struct du_rect){0,0,300,200},"");assert(edit);
    edit->data=&ta;du_focus(&note,1);
    char doc[3000];for (unsigned q=0;q<sizeof(doc);q++)doc[q]=q%61==60 ? '\n' : 'x';
    assert(!du_ta_set_text(&ta,doc,sizeof(doc)));du_ta_fit(&ta,edit->box);
    struct desk_box fixed=d.clients[a->slot].frame;
    int prior=-1;
    for (unsigned q=0;q<5;q++) {
        du_ta_select(&ta,61*q+q*9,61*q+q*9);du_render(&note);
        struct du_rect caret=du_active_text_caret(&note);assert(caret.w==1);
        struct ciuki_message cm;shell_message(&cm,DESK_TEXT_CARET,20);
        desk_put32(cm.data+4,(unsigned)caret.x);desk_put32(cm.data+8,(unsigned)caret.y);
        desk_put32(cm.data+12,(unsigned)caret.w);desk_put32(cm.data+16,(unsigned)caret.h);
        wm_send(a,&cm);step("native text caret moved");
        assert(!memcmp(&fixed,&d.clients[a->slot].frame,sizeof(fixed)));
        assert(d.clients[a->slot].text_caret.x==caret.x);
        struct desk_box content=desk_content(&d.clients[a->slot]);
        assert(d.acc.mag_source.x+d.acc.mag_source.w/2==content.x+caret.x);
        if (prior>=0) assert(d.acc.mag_source.x!=prior);
        prior=d.acc.mag_source.x;
    }
    du_ta_move(&ta,DU_TA_DOC_END,0);assert(ta.top>0);
    struct du_rect scrolled=du_active_text_caret(&note);assert(scrolled.w && scrolled.y<200);
    struct ciuki_message cm;shell_message(&cm,DESK_TEXT_CARET,20);
    desk_put32(cm.data+4,(unsigned)scrolled.x);desk_put32(cm.data+8,(unsigned)scrolled.y);
    desk_put32(cm.data+12,1);desk_put32(cm.data+16,(unsigned)scrolled.h);wm_send(a,&cm);step("scrolled native caret");
    struct access_mag_box tracked=d.acc.mag_source;
    uint64_t stamp=d.clients[a->slot].text_caret_stamp;
    wm_send(a,&cm);step("unchanged caret");assert(d.clients[a->slot].text_caret_stamp==stamp);
    assert(!memcmp(&tracked,&d.acc.mag_source,sizeof(tracked)));
    /* Mixed tracking: pointer movement wins, next caret movement wins back. */
    d.sh.cfg.access.mag_follow=ACC_MAG_MOUSE|ACC_MAG_TEXT;access_settings();
    pointer_to(580,430);step("pointer supersedes caret");
    assert(d.acc.mag_source.x!=tracked.x);
    desk_put32(cm.data+4,100);wm_send(a,&cm);step("caret supersedes pointer");
    struct desk_box content=desk_content(&d.clients[a->slot]);
    assert(d.acc.mag_source.x+d.acc.mag_source.w/2==content.x+100);
    /* Partially outside the backing surface clips, and oversized packets fail parsing. */
    desk_put32(cm.data+4,(unsigned)-2);desk_put32(cm.data+12,4);wm_send(a,&cm);step("caret clipped");
    assert(d.clients[a->slot].text_caret.x==0 && d.clients[a->slot].text_caret.w==2);
    struct desk_packet parsed;desk_put32(cm.data+12,2049);assert(!desk_parse(&cm,1,&d.clients[a->slot].info,&parsed));
    desk_put32(cm.data+12,1);desk_put32(cm.data+4,20);
    desk_focus(&d,-1);wm_send(a,&cm);step("unfocused caret discarded");assert(!d.clients[a->slot].text_caret.w);
    desk_focus(&d,a->slot);wm_send(a,&cm);desk_minimize(&d,a->slot);wm_send(a,&cm);
    step("minimized caret discarded");assert(!d.clients[a->slot].text_caret.w);
    desk_minimize(&d,a->slot);desk_focus(&d,a->slot);wm_send(a,&cm);d.clients[a->slot].unresponsive=1;
    desk_put32(cm.data+4,70);wm_send(a,&cm);step("unresponsive caret discarded");
    assert(d.clients[a->slot].text_caret.x==20);d.clients[a->slot].unresponsive=0;
    du_ta_free(&ta);
    /* V3 authenticates both peer and the live window generation. */
    int v=wm_v3_window(DESK_V3_OVERLAPPED,-1,90,200,300,200);assert(v>=0);desk_focus(&d,v);
    struct desk_client *vc=&d.clients[v];struct ciuki_message vcm;
    v3msg(&vcm,DESK_TEXT_CARET,16,vc->v3_id,vc->v3_generation);
    desk_put32(vcm.data+16,35);desk_put32(vcm.data+20,60);desk_put32(vcm.data+24,2);desk_put32(vcm.data+28,14);
    assert(!desk_v3_receive(&d,v3_root,&vcm));step("Win32 backing caret followed");assert(vc->text_caret.x==35);
    desk_put32(vcm.data+16,160);assert(!desk_v3_receive(&d,v3_root,&vcm));step("Win32 caret navigated");assert(vc->text_caret.x==160);
    desk_put32(vcm.data+12,vc->v3_generation+1);assert(desk_v3_receive(&d,v3_root,&vcm)<0);
    step("stale generation rejected");assert(vc->text_caret.x==160);
    desk_put32(vcm.data+12,vc->v3_generation);vcm.sender_pid++;
    assert(desk_v3_receive(&d,v3_root,&vcm)<0);step("forged caret peer dropped");assert(!vc->window);
    d.sh.cfg.access.mag_follow=ACC_MAG_FOCUS;access_settings();
    (void)desk_internal_open(&d,DESK_INTERNAL_ABOUT); step("window above the source");
    d.sh.cfg.access.mag_on=0; access_settings(); step("Magnifier off"); assert(!d.acc.mag_shown);
    wm_end();
}
static void row_taskbar_customization(unsigned m)
{
    row_name="G20 taskbar customization"; wm_begin(m,1);
    (void)app_open("files",300,200,40,60); (void)app_open("calc",220,150,260,140);
    struct desk_box quick=desk_quick_launch_button(&d); assert(quick.w && quick.h);
    click(quick.x+quick.w/2,quick.y+quick.h/2,CIUKI_BUTTON_LEFT);
    assert(d.focus<0); step("Quick Launch Show Desktop");
    assert(desk_show_desktop(&d)>0); step("Show Desktop undo restores the windows");
    wm_end(); wm_begin(m,1);
    d.sh.cfg.quick_launch=0; desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
    assert(!desk_quick_launch_button(&d).w);
    step("Quick Launch hidden and taskbar repainted");
    d.sh.cfg.quick_launch=1; d.sh.cfg.taskbar_clock=0;
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
    assert(desk_quick_launch_button(&d).w && desk_shell_clock_box(&d).w==0);
    step("Quick Launch restored and clock hidden");
    d.sh.cfg.taskbar_clock=1; desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
    step("clock restored");
    wm_end();
}
#include "window_custom_test.h"
/* fx-28, appended after the existing model rows. */
static void row_fixed_arrange(unsigned m)
{
    row_name="fixed-size arrange"; wm_begin(m,1);
    struct fake_app *a=app_open("control",300,220,80,80);
    struct fake_app *b=app_open("control",320,240,230,190); (void)b; /* resizable Control Panel browser */
    struct desk_client *fixed=&d.clients[a->slot]; fixed->resizable=0;
    struct desk_box original=fixed->frame; step("fixed Display Properties");
    int kinds[]={DESK_ARRANGE_CASCADE,DESK_ARRANGE_TILE_H,DESK_ARRANGE_TILE_V};
    for (unsigned k=0;k<3;k++) {
        assert(desk_arrange(&d,kinds[k])==2);
        assert(fixed->frame.w==original.w && fixed->frame.h==original.h); step("arranged with fixed dialog");
        assert(desk_arrange_undo(&d)==2); assert(!memcmp(&fixed->frame,&original,sizeof(original))); step("Undo with fixed dialog");
    }
    wm_end();
}
static void row_review_content(unsigned m)
{
    row_name="screenshot review content"; wm_begin(m,1);
    struct fake_app *a=app_open("control",400,280,100,80);
    struct desk_client *c=&d.clients[a->slot];
    uint32_t *pixels=(uint32_t *)c->pixels;
    struct du_canvas canvas={.pixels=pixels,.width=400,.height=280,.clip={0,0,400,280}};
    const char *states[]={"(None)","Blank","Ciuki logo","Starfield","Password protection unavailable", "313,524,224 bytes 299 MB", "DIB \xe2\x80\x94 2 formats", "\xe2\x86\x90 \xe2\x86\x92"};
    for (unsigned k=0;k<sizeof(states)/sizeof(*states);k++) {
        du_fill(&canvas,(struct du_rect){0,0,400,280},desk_theme->face);
        du_text(&canvas,14,18,states[k],desk_theme->ink);
        struct ciuki_message damage; shell_message(&damage,DESK_DAMAGE,24);
        desk_put32(damage.data+12,400); desk_put32(damage.data+16,280); wm_send(a,&damage);
        step("changed saver selection, preview, drive data or extended glyphs");
        desk_menu_open(&d,SH_MENU_START,20,40); step("covered by shell menu"); desk_menu_close(&d); step("exposed changed control content");
    }
    wm_end();
}
static void row_icon_sort(unsigned m)
{
    row_name="G19 icon sorting"; wm_begin(m,1);
    d.sh.cfg.icon_sort=3; d.sh.icon_count=0; desk_shell_apply(&d);
    assert(d.sh.cfg.icon_sort==3); step("sort by Date selected and icons rebuilt");
    wm_end();
}
static void row_icon_auto_arrange(unsigned m)
{
    row_name="G19 Auto Arrange"; wm_begin(m,1);
    assert(cfg_icon_move(&d.sh.cfg,"/Computer",190,100));
    d.sh.icon_count=0; desk_shell_apply(&d); step("manually positioned system icon");
    d.sh.cfg.icon_auto_arrange=1; cfg_icons_arrange(&d.sh.cfg); d.sh.icon_count=0; desk_shell_apply(&d);
    assert(d.sh.cfg.icon_auto_arrange); step("Auto Arrange returns icons to the grid");
    wm_end();
}
static void row_icon_keyboard(unsigned m)
{
    row_name="G19 desktop keyboard"; wm_begin(m,1);
    tap(DU_KEY_HOME); assert(d.sh.icon_selected==0); step("Home selects the first icon");
    tap(DU_KEY_END); assert(d.sh.icon_selected==d.sh.icon_count-1); step("End selects the last icon");
    tap(0x32); assert(d.sh.icon_typeahead_length==1 && d.sh.icon_typeahead[0]=='m');
    assert(d.sh.icon_selected==0); step("type-ahead selects My Computer");
    wm_end();
}
static void row_system_icon_rename(unsigned m)
{
    row_name="G19 system icon rename"; wm_begin(m,1);
    tap(DU_KEY_HOME); tap(DU_KEY_F2); assert(d.sh.icon_editing==0);
    snprintf(d.sh.icon_edit,sizeof(d.sh.icon_edit),"Renamed Computer");
    d.sh.icon_edit_cursor=(unsigned)strlen(d.sh.icon_edit); tap(DU_KEY_ENTER);
    assert(!strcmp(d.sh.icons[0].label,"Renamed Computer")); step("label edit is published");
    wm_end();
}
static void row_wallpaper_change(unsigned m)
{
    row_name="G19 wallpaper change"; wm_begin(m,1);
    snprintf(d.sh.cfg.wallpaper,sizeof(d.sh.cfg.wallpaper),"builtin:%s",desk_builtin_wallpapers[1].id);
    d.sh.want_wallpaper=1; assert(!desk_shell_wallpaper_update(&d)); step("wallpaper settings publish a new background");
    wm_end();
}
static void row_shortcut_wizard(unsigned m)
{
    row_name="G19 Create Shortcut"; wm_begin(m,1);
    desk_folder_shortcut_begin(&d); assert(d.sh.folder->wizard==1); step("wizard target page");
    strcpy(d.sh.folder->shortcut_target,"/missing-g19-target"); desk_folder_shortcut_action(&d,3);
    assert(d.sh.folder->wizard==1 && d.sh.folder->wizard_error[0]); step("missing target stays on the target page with an error");
    desk_folder_shortcut_action(&d,1); assert(d.sh.folder->wizard==3); step("Browse target picker");
    desk_folder_shortcut_action(&d,4); step("Browse Cancel returns to target");
    strcpy(d.sh.folder->shortcut_target,"/Documents"); desk_folder_shortcut_action(&d,3);
    assert(d.sh.folder->wizard==2); step("wizard name page");
    desk_folder_shortcut_action(&d,2); step("Back keeps target");
    desk_folder_shortcut_close(&d); step("Cancel exposes desktop"); wm_end();
}
static void row_icon_metrics(unsigned m)
{
    row_name="G19 icon appearance"; wm_begin(m,1);
    d.sh.cfg.icon_spacing_x=124; d.sh.cfg.icon_spacing_y=120; d.sh.cfg.icon_font=DESK_FONT_MONO;
    desk_shell_apply(&d); step("Appearance Apply changes spacing and caption font");
    d.sh.cfg.icon_spacing_x=60; d.sh.cfg.icon_spacing_y=60; d.sh.cfg.icon_font=DESK_FONT_LARGE;
    desk_shell_apply(&d); step("minimum spacing clips large captions within each cell"); wm_end();
}
static void row_icon_visibility(unsigned m)
{
    row_name="G19 Show Desktop Icons"; wm_begin(m,1);
    d.sh.cfg.desktop_icons=0; desk_shell_apply(&d); step("hide desktop icons");
    d.sh.cfg.desktop_icons=1; desk_shell_apply(&d); step("show saved icons"); wm_end();
}
static void row_system_menus(unsigned m)
{
    row_name="G19 system icon menus"; wm_begin(m,1);
    int system[]={0,1,2,d.sh.folder ? (int)d.sh.folder->model.count+3+(!!d.pictures_exists) : 3};
    for (unsigned k=0;k<4;k++) {
        d.sh.menu_owner=system[k]; desk_menu_open(&d,SH_MENU_ICON,300,160); step("system context menu");
        tap(DU_KEY_ESC); step("context menu dismissed");
    }
    wm_end();
}
static void row_desktop_refresh(unsigned m)
{
    row_name="G19 Refresh"; wm_begin(m,1);
    desk_menu_open(&d,SH_MENU_DESKTOP,300,160); step("desktop context menu");
    tap(0x21); /* Refresh access key F */
    step("Refresh rescans and repaints without discarding layout settings"); wm_end();
}
static void row_resolution_layout(unsigned m)
{
    row_name="G19 resolution positions"; wm_begin(m,1);
    assert(cfg_icon_move_at(&d.sh.cfg,"/Computer",800,600,270,140));
    assert(cfg_icon_move_at(&d.sh.cfg,"/Computer",d.width,d.height,170,90));
    desk_shell_apply(&d); step("current resolution reads its own position");
    assert(d.sh.icons[0].box.x==170);
    assert(cfg_icons_arrange_at(&d.sh.cfg,d.width,d.height)); desk_shell_apply(&d); step("Arrange clears only current resolution");
    int x,y; assert(cfg_icon_position_at(&d.sh.cfg,"/Computer",800,600,&x,&y) && x==270 && y==140);
    wm_end();
}
static int g19_record_launch(struct desktop *dd, const struct desk_launch_record *record)
{ (void)dd; assert(strstr(record->arguments,"report.txt")); return 0; }
static void row_icon_drop_targets(unsigned m)
{
    row_name="G19 icon drop targets"; wm_begin(m,1);
    g19_drop_fixture=1; d.sh.folder->command=DF_REFRESH; desk_folder_service(&d); d.v3_launch=g19_record_launch;
    step("executable desktop icon");
    struct fake_app *files=app_open("files",220,160,300,220);
    assert(files_drag_begin(files,1)); int x,y; icon_point(3,&x,&y); pointer_to(x,y);
    assert(d.sh.dnd.kind==SH_DROP_PROGRAM); step("program icon highlights as an open target");
    press(CIUKI_BUTTON_LEFT,0); step("drop opens program with file arguments, leaving sources intact");
    assert(files_drag_begin(files,2)); pointer_to(200,180); key(0x1d,1); key(0x2a,1);
    assert(d.sh.dnd.effect==FM_EFFECT_LINK); step("Ctrl Shift creates a shortcut cursor");
    press(CIUKI_BUTTON_RIGHT,0); step("right drag menu enables Create Shortcut(s) Here");
    tap(DU_KEY_ESC); key(0x2a,0); key(0x1d,0); step("cancel link drop");
    /* fx-explorerperf round 6: a compressed (zipped) folder's icon takes dropped items as a folder does (Windows XP): a
     * move on its volume, Ctrl a copy, never a shortcut; the icon highlights (the drop hands the items to Files) */
    g19_drop_fixture=2; d.sh.folder->command=DF_REFRESH; desk_folder_service(&d); turn(16666667ull);
    assert(files_drag_begin(files,1)); icon_point(3,&x,&y); pointer_to(x,y); turn(16666667ull);
    assert(d.sh.dnd.kind==SH_DROP_ZIP && d.sh.dnd.effect==FM_EFFECT_MOVE && d.sh.dnd.drop_index==3);
    key(0x1d,1); turn(16666667ull); assert(d.sh.dnd.kind==SH_DROP_ZIP && d.sh.dnd.effect==FM_EFFECT_COPY);
    key(0x2a,1); turn(16666667ull); assert(d.sh.dnd.effect==FM_EFFECT_NONE);   /* Ctrl+Shift: no shortcut in an archive */
    tap(DU_KEY_ESC); key(0x2a,0); key(0x1d,0); turn(16666667ull); assert(!d.sh.dnd.active);
    wm_end();
}
static void row_wallpaper_pattern(unsigned m)
{
    row_name="G19 wallpaper patterns"; wm_begin(m,1);
    strcpy(d.sh.cfg.wallpaper,"none"); d.sh.cfg.wallpaper_pattern=3;
    assert(!desk_shell_wallpaper_update(&d) || d.sh.wall_valid); /* invalidate below when replacing a retained frame */
    d.sh.wall_valid=0; assert(!desk_shell_wallpaper_update(&d)); step("Pattern Apply paints desktop colour and mask");
    d.sh.cfg.wallpaper_pattern=0; d.sh.wall_valid=0;
    assert(!desk_shell_wallpaper_update(&d)); step("None restores solid desktop background"); wm_end();
}
static void row_drag_layout_chords(unsigned m)
{
    row_name="drag modifiers and layout chords"; wm_begin(m,1);
    assert(d.sh.cfg.layout_switch==CFG_SWITCH_ALT_SHIFT);
    struct fake_app *files=app_open("files",220,160,300,220);
    for (int choice=CFG_SWITCH_NONE;choice<=CFG_SWITCH_CTRL_SHIFT;choice++) {
        d.sh.cfg.layout_switch=choice;
        for (unsigned button=1;button<=2;button++) for (unsigned order=0;order<2;order++) for (unsigned side=0;side<2;side++) {
            int ctrl=side ? 0x11d : 0x1d, shift=side ? 0x36 : 0x2a;
            int first=order ? shift : ctrl, second=order ? ctrl : shift;
            int layout=d.sh.cfg.keyboard;
            assert(files_drag_begin(files,button)); pointer_to(200,180);
            key(first,1); key(second,1);
            assert(d.sh.cfg.keyboard==layout && d.sh.dnd.effect==FM_EFFECT_LINK);
            assert(d.sh.dnd.keys==(FM_KEY_CTRL|FM_KEY_SHIFT));
            step("either drag button and modifier order shows Link without switching layout");
            key(second,2); assert(d.sh.cfg.keyboard==layout && d.sh.dnd.effect==FM_EFFECT_LINK);
            key(first,0); assert(d.sh.dnd.effect==(order ? FM_EFFECT_COPY : FM_EFFECT_MOVE));
            key(first,1); assert(d.sh.dnd.effect==FM_EFFECT_LINK && d.sh.cfg.keyboard==layout);
            tap(DU_KEY_ESC); assert(!d.sh.dnd.active);
            press(button==2 ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT,0);
            key(second,2); assert(d.sh.cfg.keyboard==layout);
            key(second,0); key(first,0);
            assert(!d.sh.modifiers && !d.layout_chord && !d.layout_ctrl && !d.layout_shift);
            step("modifier releases restore feedback and cancelled chords never switch later");
        }
        int layout=d.sh.cfg.keyboard;
        assert(files_drag_begin(files,1)); pointer_to(200,180);
        key(0x38,1); key(0x2a,1);
        assert(d.sh.cfg.keyboard==layout && d.sh.dnd.effect==FM_EFFECT_LINK);
        step("Left Alt+Shift belongs to the active drag");
        tap(DU_KEY_ESC); press(CIUKI_BUTTON_LEFT,0); key(0x2a,0); key(0x38,0);
        int modifier=choice==CFG_SWITCH_CTRL_SHIFT ? 0x1d : 0x38;
        int next=choice==CFG_SWITCH_NONE ? layout : cfg_keyboard_next(&d.sh.cfg,1);
        key(modifier,1); key(0x2a,1); assert(d.sh.cfg.keyboard==layout);
        key(0x2a,0); key(modifier,0);assert(d.sh.cfg.keyboard==next);
        assert(!d.sh.levels && !d.sh.modifiers);
        step("a fresh chord after the drag obeys the selected layout policy");
    }
    struct fake_app *other=app_open("ciuknote",120,120,300,220);
    d.sh.cfg.keyboard_default=CFG_KEYS_IT;
    for(int policy=CFG_SWITCH_ALT_SHIFT;policy<=CFG_SWITCH_CTRL_SHIFT;policy++) {
        d.sh.cfg.layout_switch=policy;
        int modifier=policy==CFG_SWITCH_ALT_SHIFT ? 0x38 : 0x1d;
        desk_focus(&d,files->slot);desk_layout_select(&d,files->slot,CFG_KEYS_IT);
        key(modifier,1);key(0x2a,1);tap(0x11);key(0x2a,0);key(modifier,0);
        assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        key(modifier,1);tap(0x11);key(0x2a,1);key(modifier,0);key(0x2a,0);
        assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        key(0x11,1);key(modifier,1);key(0x2a,1);key(0x11,0);key(modifier,0);key(0x2a,0);
        assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        key(modifier,1);key(0x2a,1);desk_focus(&d,other->slot);
        key(0x2a,0);key(modifier,0);assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        desk_focus(&d,files->slot);
        key(modifier,1);d.v3_lease_state=1;key(0x2a,1);
        d.v3_lease_state=0;key(0x2a,0);key(modifier,0);assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        key(modifier,1);key(0x2a,1);
        struct ciuki_input_event cut={.type=CIUKI_INPUT_RESYNC,.monotonic_ns=d.now_ns};
        desk_input(&d,&cut);key(0x2a,2);key(0x2a,0);key(modifier,0);
        assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        key(modifier,1);key(0x2a,1);key(0x2a,0);key(modifier,0);
        assert(d.sh.cfg.keyboard==CFG_KEYS_US && d.sh.cfg.keyboard_default==CFG_KEYS_IT);
        desk_focus(&d,other->slot);assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        desk_focus(&d,files->slot);assert(d.sh.cfg.keyboard==CFG_KEYS_US);
        static struct ciuki_settings persisted;
        desk_preferences_persistent(&d,&persisted);
        assert(persisted.keyboard==CFG_KEYS_IT && persisted.keyboard_default==CFG_KEYS_IT);
        desk_layout_reload(&d,CFG_KEYS_IT);assert(d.sh.cfg.keyboard==CFG_KEYS_US);
        d.sh.cfg.keyboard_mask=1u<<CFG_KEYS_IT;desk_layout_reload(&d,CFG_KEYS_IT);
        key(modifier,1);key(0x2a,1);key(modifier,0);key(0x2a,0);
        assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
        d.sh.cfg.keyboard_mask=3;
    }
    step("clean release, interleaved game keys, focus, lease, VM resync, foreground locale and durable default");
    int one=wm_v3_window(DESK_V3_OVERLAPPED,-1,20,40,180,100);
    int two=wm_v3_window(DESK_V3_OVERLAPPED,-1,60,80,180,100);
    int three=wm_v3_window(DESK_V3_OVERLAPPED,-1,100,120,180,100);
    assert(one>=0 && two>=0 && three>=0);
    int windows[]={one,two,three};
    for(unsigned k=0;k<3;k++) {
        struct desk_client *c=&d.clients[windows[k]];struct ciuki_message identity;
        v3msg(&identity,DESK_V3_WIN32_HWND,8,c->v3_id,c->v3_generation);
        desk_put32(identity.data+16,100+k);desk_put32(identity.data+20,k==2 ? 72 : 71);
        assert(!desk_v3_receive(&d,v3_root,&identity));
    }
    struct desk_client *c=&d.clients[one];struct ciuki_message locale;
    v3msg(&locale,DESK_INPUT_SETTINGS,12,c->v3_id,c->v3_generation);
    desk_put32(locale.data+16,DESK_INPUT_LAYOUT);desk_put32(locale.data+20,CFG_KEYS_US);
    desk_put32(locale.data+24,DESK_INPUT_THREAD_LAYOUT);
    desk_focus(&d,one);assert(!desk_v3_receive(&d,v3_root,&locale));
    assert(d.sh.cfg.keyboard==CFG_KEYS_US && d.sh.cfg.keyboard_default==CFG_KEYS_IT);
    desk_focus(&d,two);assert(d.sh.cfg.keyboard==CFG_KEYS_US);
    desk_focus(&d,three);assert(d.sh.cfg.keyboard==CFG_KEYS_IT);
    assert(!desk_v3_receive(&d,v3_root,&locale) && d.sh.cfg.keyboard==CFG_KEYS_IT);
    int lx,ly;assert(!strcmp(desk_shell_language_label(&d,&lx,&ly),"IT"));
    desk_put32(locale.data+20,CFG_KEYS_COUNT);
    assert(desk_v3_receive(&d,v3_root,&locale)==-EINVAL && d.sh.cfg.keyboard==CFG_KEYS_IT);
    desk_put32(locale.data+20,CFG_KEYS_US);desk_put32(locale.data+8,0);desk_put32(locale.data+12,0);
    assert(desk_v3_receive(&d,v3_root,&locale)<0); /* a process-global query cannot activate a thread */
    step("authenticated window-scoped locale, shared thread, foreground indicator and invalid requests");
    wm_end();
}
static void row_recovery(unsigned m)
{
    /* G14: Safe mode labels the background's four corners; a Command prompt
     * only start shows no desktop icons until the Terminal's WIN. Both are
     * background content: windows over them and their removal repaint it. */
    row_name="safe mode and command prompt"; wm_begin(m,1);
    struct desk_box all={0,0,(int)d.width,(int)d.height};
    d.safe_mode=1; d.sh.background_valid=0; desk_damage_add(&d.damage,all,d.width,d.height);
    step("Safe mode labels in the four corners");
    struct fake_app *a=app_open("files",300,200,0,DESK_TOPBAR); step("a window over a corner label");
    desk_move(&d,a->slot,200,200); step("the corner label exposed again");
    d.terminal_shell=1; d.sh.background_valid=0; desk_damage_add(&d.damage,all,d.width,d.height);
    step("command prompt only: no desktop icons");
    assert(!desk_recovery_win(&d) && !d.terminal_shell); step("WIN: the icons return");
    wm_end();
}
/* G29D appended events use the real maintenance controller and worker. */
static void row_startup_disk_tools(unsigned m)
{
    row_name="startup disk tools"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,400,0,DESK_TOPBAR);
    maintenance_ui_scenario(disk_ui_present,a);
    app_close(a); step("startup disk tools close"); wm_end();
}
static void g30b_register(const char *name)
{
    snprintf(d.programs[d.program_count].name, sizeof(d.programs[0].name), "%s", name);
    snprintf(d.programs[d.program_count].path, sizeof(d.programs[0].path), "/Programs/%s", name); d.program_count++;
}
static void row_g30b_performance(unsigned m)
{
    row_name="G30B Performance settings"; wm_begin(m,1);
    struct fake_app *panel=app_open("control",440,330,40,60);
    struct fake_app *cover=app_open("ciuknote",200,140,320,130); step("Performance partly covered");
    app_paint(panel,20,45,390,250,0x113377); step("File System property sheet opens");
    app_paint(panel,40,120,330,70,0x5577aa); step("role and read-ahead edited");
    app_paint(panel,20,45,390,250,0x337755); step("Graphics Full/None and Virtual Memory settings");
    app_paint(panel,30,245,350,40,0xaa3344); step("invalid sizes or failed save reported");
    app_paint(panel,20,45,390,250,0x335588); step("Cancel or successful save closes sheet");
    app_close(cover); step("property result exposed"); wm_end();
}
static void row_g30b_schedule(unsigned m)
{
    row_name="G30B Scheduler conditions and result"; wm_begin(m,1); g30b_register("schedtask");
    struct fake_app *tasks=app_open("schedtask",440,330,80,60);
    struct fake_app *cover=app_open("ciuknote",200,140,320,130); step("Scheduled Tasks partly covered");
    app_paint(tasks,20,45,390,250,0x447799); step("Settings idle, deadline and power controls");
    app_paint(tasks,30,130,350,100,0x889955); step("conditions edited and validated");
    app_paint(tasks,20,45,390,250,0x335577); step("Apply or Cancel returns to task list");
    app_paint(tasks,180,80,200,22,0x99aa22); step("running state from service");
    app_paint(tasks,180,80,200,22,0x228855); step("completion exit code or start error");
    app_close(cover); step("updated result exposed"); wm_end();
}
static void row_g30b_network(unsigned m)
{
    row_name="G30B System Monitor network"; wm_begin(m,1); g30b_register("sysmon");
    struct fake_app *monitor=app_open("sysmon",440,330,80,60);
    struct fake_app *cover=app_open("ciuknote",200,140,320,130); step("System Monitor partly covered");
    app_paint(monitor,20,60,390,220,0x229955); step("Add adapter error counter");
    app_paint(monitor,20,60,390,180,0x337766); step("receive/transmit/error sample and chart");
    app_paint(monitor,20,245,390,35,0x779944); step("numeric and legend values");
    app_paint(monitor,20,60,390,220,0x334455); step("adapter reset or unavailable source");
    app_close(cover); step("counter changes exposed"); wm_end();
}
static void row_g26c_print(unsigned m)
{
    row_name="G26C paginated Print and Page Setup";wm_begin(m,1);
    struct fake_app *a=app_open("netsurf",360,280,90,60);
    app_paint(a,20,40,310,205,0x723416);step("browser Print dialog opens over the full document");
    app_paint(a,40,100,260,22,0x819273);step("printer copies range and print-to-file edited");
    app_paint(a,0,0,360,280,0x357111);step("Cancel exposes the document");
    app_paint(a,20,40,310,205,0x635812);step("Page Setup opens");
    app_paint(a,30,80,280,90,0x871234);step("paper landscape and margins edited");
    app_paint(a,0,0,360,280,0x357111);step("Page Setup accepted");
    app_paint(a,40,90,260,80,0x123678);step("queued or failed print status");wm_end();
}
static void row_g26c_download(unsigned m)
{
    row_name="G26C download Open and Open With";wm_begin(m,1);
    int browser=wm_v3_window(DESK_V3_OVERLAPPED,-1,40,60,320,220);assert(browser>=0);
    struct desk_client *c=&d.clients[browser];struct ciuki_message request;
    const char *arg="--file-action=348:/Documents/a file.txt";unsigned n=strlen(arg);
    v3msg(&request,DESK_V3_LAUNCH,13+n,c->v3_id,c->v3_generation);
    desk_put32(request.data+16,5);memcpy(request.data+20,"files",5);
    desk_put32(request.data+25,n);memcpy(request.data+29,arg,n);
    strcpy(d.clients[v3_root].application,"other");assert(desk_v3_receive(&d,v3_root,&request)==-EPERM);
    step("nonbrowser file launch refused");
    strcpy(d.clients[v3_root].application,"netsurf");assert(!desk_v3_receive(&d,v3_root,&request));
    struct fake_app *files=last_app;assert(files);app_spawned(files);app_create_window(files);step("Files opens for saved download");
    app_paint(files,0,0,files->w,files->h,0x572903);step("Open With program and Always use chooser");
    app_close(files);step("Open With closes exposing browser");wm_end();
}
static void row_g26c_programs(unsigned m)
{
    row_name="G26C Internet Programs actions";wm_begin(m,1);
    struct fake_app *a=app_open("control",360,280,110,50);
    app_paint(a,10,30,340,220,0x485793);step("Programs default and File Types actions enabled");
    app_paint(a,10,244,340,22,0x673211);step("default browser success or error status");
    struct fake_app *files=app_open("files",360,280,190,110);step("shared File Types opens");
    app_paint(files,20,40,300,200,0x196547);step("shared browser association edited");
    app_close(files);step("File Types closes");wm_end();
}
static void row_g26c_launch_error(unsigned m)
{
    row_name="G26C asynchronous new-window error";wm_begin(m,1);
    struct fake_app *a=app_open("netsurf",360,240,90,70);
    app_paint(a,0,218,360,22,0x351278);step("new-window request queued status");
    app_paint(a,0,218,360,22,0x832170);step("desktop late launch refusal status without opener navigation");
    wm_end();
}
/* fx-q3vise: ShellExecute(Ex) of a folder by a Win32 program (the VISE
 * installer opens each Start-menu folder it filled): a window that carries a
 * Win32 HWND may open Files on an absolute folder path, nothing else. */
#include "browser_launch.h"
static int folder_launch(int window,const char *title,const char *arg)
{
    struct desk_client *c=&d.clients[window];struct ciuki_message request;
    unsigned t=(unsigned)strlen(title),n=(unsigned)strlen(arg);
    v3msg(&request,DESK_V3_LAUNCH,8+t+n,c->v3_id,c->v3_generation);
    desk_put32(request.data+16,t);memcpy(request.data+20,title,t);
    desk_put32(request.data+20+t,n);memcpy(request.data+24+t,arg,n);
    last_app=NULL;last_launch_arg[0]=0;
    return desk_v3_receive(&d,v3_root,&request);
}
static void row_q3vise_folder(unsigned m)
{
    row_name="fx-q3vise Win32 folder opens Files";wm_begin(m,1);
    int program=wm_v3_window(DESK_V3_POPUP,-1,40,60,1,1);assert(program>=0);
    const char *folder="/WINDOWS/Start Menu/Programs/Quake 3 Arena Demo";
    strcpy(d.clients[v3_root].application,"setup");   /* a Win32 program, not the browser of the G26C rows */
    d.clients[program].v3_win32_hwnd=0;
    assert(folder_launch(program,"files",folder)==-EPERM && !last_app);step("a window without a Win32 HWND is refused");
    d.clients[program].v3_win32_hwnd=0x1234;
    const char *refused[]={"--open=/Documents","--file-action=348:/Documents/a.txt","Documents","/","/Documents/../system",
        "/Documents/./x","/Documents//x"};
    for (unsigned k=0;k<sizeof(refused)/sizeof(*refused);k++) assert(folder_launch(program,"files",refused[k])==-EPERM && !last_app);
    assert(folder_launch(program,"ciuknote","/Documents")==-EPERM && !last_app);
    assert(folder_launch(program,"control","/Documents")==-EPERM && !last_app);
    /* A control character never parses (the desktop ends that connection); the rule refuses it too. */
    assert(!desk_folder_argument("/Documents/a\001b") && desk_folder_argument(folder));
    char longest[DESK_ARG_MAX+2]="/"; memset(longest+1,'a',DESK_ARG_MAX); longest[DESK_ARG_MAX+1]=0;
    assert(!desk_folder_argument(longest)); longest[DESK_ARG_MAX]=0; assert(desk_folder_argument(longest));
    step("options, relative, traversal and other programs refused");
    assert(!folder_launch(program,"files",folder) && last_app && !strcmp(last_launch_arg,folder));
    struct fake_app *files=last_app;app_spawned(files);app_create_window(files);step("Files opens on the folder");
    app_close(files);step("Files closes");wm_end();
}
/* G16B: append after all existing scenarios; actual toolkit pixels travel
 * through the same client DAMAGE route as an application window. */
static int common_lister(void *ctx,const char *path,struct du_file_entry *out,unsigned cap,unsigned *count)
{
    (void)ctx; (void)path; *count=0;
    const char *names[]={"Folder","alpha.txt","beta.txt","gamma.txt"};
    for (unsigned i=0;i<4 && i<cap;i++) {
        memset(&out[i],0,sizeof(out[i])); snprintf(out[i].name,sizeof(out[i].name),"%s",names[i]);
        out[i].directory=i==0; out[i].size=1234; (*count)++;
    }
    return 0;
}
static int common_mkdir(void *ctx,const char *path) { (void)ctx; (void)path; return 0; }
static int common_rename(void *ctx,const char *from,const char *to) { (void)ctx; (void)from; (void)to; return 0; }
static struct du_widget *common_widget(struct du_ui *u,int id)
{
    for (unsigned i=0;i<u->dialog.count;i++) if (u->dialog.items[i].id==id) return &u->dialog.items[i];
    assert(0); return NULL;
}
static void common_input(struct du_ui *u,unsigned type,unsigned code,int value,int value2)
{
    struct ciuki_input_event event={.type=type,.code=code,.value=value,.value2=value2,.monotonic_ns=wm_clock};
    du_input(u,&event);
}
static void common_click(struct du_ui *u,struct du_rect r)
{
    common_input(u,CIUKI_INPUT_MOTION,0,r.x+r.w/2,r.y+r.h/2);
    common_input(u,CIUKI_INPUT_BUTTON,1,1,0); common_input(u,CIUKI_INPUT_BUTTON,1,0,0);
}
static void common_key(struct du_ui *u,unsigned key)
{ common_input(u,CIUKI_INPUT_KEY,key,1,0); common_input(u,CIUKI_INPUT_KEY,key,0,0); }
static void row_common_files(unsigned m)
{
    row_name="G16B file selection, Read Only and large icons"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,440,20,40); static struct du_ui ui;
    du_init(&ui,(uint32_t *)d.clients[a->slot].pixels,560,440);
    static char files[1024]; struct du_file_result result={.files=files,.capacity=sizeof(files)};
    struct du_file_options options={.flags=DU_FILE_ALLOW_MULTIPLE|DU_FILE_READONLY_BOX,.folder="/docs",.lister=common_lister,.result=&result};
    assert(!du_file_open(&ui,1,&options)); wm_toolkit_damage(a,&ui); step("file dialog Read Only");
    struct du_widget *list=common_widget(&ui,-3000);
    common_click(&ui,du_list_label(list,1));
    common_input(&ui,CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0); common_click(&ui,du_list_label(list,2)); common_input(&ui,CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    wm_toolkit_damage(a,&ui); step("multiple file selection");
    common_click(&ui,common_widget(&ui,-9404)->box); wm_toolkit_damage(a,&ui); step("Read Only checked");
    common_click(&ui,common_widget(&ui,-9403)->box); wm_toolkit_damage(a,&ui); step("large icon view");
    common_key(&ui,DU_KEY_ESC); wm_toolkit_damage(a,&ui); step("file dialog removed"); wm_end();
}
static void row_common_script(unsigned m)
{
    row_name="G16B Font Script combo"; wm_begin(m,1);
    struct fake_app *a=app_open("ciuknote",560,440,20,40); static struct du_ui ui;
    du_init(&ui,(uint32_t *)d.clients[a->slot].pixels,560,440);
    assert(!du_font_dialog(&ui,1,NULL,NULL,0,0,NULL,NULL)); wm_toolkit_damage(a,&ui); step("shared font dialog");
    common_click(&ui,common_widget(&ui,-10490)->box); assert(ui.combo_open); wm_toolkit_damage(a,&ui); step("Script list open");
    common_key(&ui,DU_KEY_ESC); wm_toolkit_damage(a,&ui); step("Script list closed");
    common_key(&ui,DU_KEY_ESC); wm_toolkit_damage(a,&ui); step("Font cancelled"); wm_end();
}
static void row_common_folder_rename(unsigned m)
{
    row_name="G16B Browse for Folder inline rename"; wm_begin(m,1);
    struct fake_app *a=app_open("files",560,440,20,40); static struct du_ui ui;
    du_init(&ui,(uint32_t *)d.clients[a->slot].pixels,560,440);
    struct du_folder_options options={.root="/docs",.initial="/docs/Folder",.lister=common_lister,.make_dir=common_mkdir,.rename_dir=common_rename};
    assert(!du_folder_dialog(&ui,1,&options)); wm_toolkit_damage(a,&ui); step("folder dialog");
    common_key(&ui,DU_KEY_F2); wm_toolkit_damage(a,&ui); step("inline rename editor");
    common_key(&ui,0x1e); wm_toolkit_damage(a,&ui); step("inline rename typing");
    common_key(&ui,DU_KEY_ESC); wm_toolkit_damage(a,&ui); step("inline rename cancelled");
    common_click(&ui,common_widget(&ui,-10601)->box); wm_toolkit_damage(a,&ui); step("new folder inline editor");
    common_key(&ui,DU_KEY_ENTER); wm_toolkit_damage(a,&ui); step("new folder name committed");
    common_key(&ui,DU_KEY_ESC); wm_toolkit_damage(a,&ui); step("folder dialog removed"); wm_end();
}

static void row_g27b_statistics(unsigned m)
{
    row_name="G27B Statistics Box";wm_begin(m,1);
    struct fake_app *a=app_open("calc",440,300,60,60);step("scientific calculator");
    app_paint(a,40,30,320,230,0x224466);step("Sta opens Statistics Box with retained data");
    app_paint(a,48,60,224,160,0x557799);step("select data and CD/CAD update rows");
    struct fake_app *cover=app_open("files",200,170,160,120);step("cover statistics list");
    app_paint(a,48,60,224,160,0x335577);step("statistics update while covered");
    app_close(cover);step("expose statistics list");
    app_paint(a,0,0,440,300,0x667788);step("RET/LOAD dismiss box and refresh display");
    app_close(a);step("close calculator");wm_end();
}
static void row_g27b_viewer_save(unsigned m)
{
    row_name="G27B rotated picture Save As";wm_begin(m,1);
    struct fake_app *a=app_open("viewer",400,300,60,60);step("rotated image");
    app_paint(a,20,30,360,240,0x227744);step("Save As opens");
    app_paint(a,60,80,280,100,0x446688);step("overwrite confirmation");
    app_paint(a,0,0,400,300,0x884466);step("cancel or successful save exposes rotated image");
    app_paint(a,80,80,240,100,0x778899);step("save failure message");
    app_paint(a,0,0,400,300,0x884466);step("dismiss failure without losing image");
    app_close(a);step("viewer closes");wm_end();
}
static void row_g27b_terminal(unsigned m)
{
    row_name="G27B terminal command output";wm_begin(m,1);
    struct fake_app *a=app_open("terminal",400,300,60,60);step("terminal prompt");
    app_paint(a,4,4,392,292,0x224466);step("FORMAT warning or refusal and summary");
    struct fake_app *cover=app_open("files",200,170,160,120);step("cover command output");
    app_paint(a,4,4,392,292,0x335577);step("RUN output or PING result while covered");
    app_close(cover);step("expose output");
    app_paint(a,4,4,392,292,0x446688);step("REG result and prompt");
    app_close(a);step("terminal closes");wm_end();
}
static void row_g27b_serial(unsigned m)
{
    row_name="G27B serial protocol selection and result";wm_begin(m,1);
    struct fake_app *a=app_open("serial",400,300,60,60);step("serial connection");
    app_paint(a,4,4,340,270,0x224466);step("YMODEM ZMODEM Kermit menu");
    app_paint(a,20,30,360,240,0x335577);step("send or receive file chooser");
    app_paint(a,0,280,400,20,0x446688);step("transfer progress status");
    app_paint(a,0,280,400,20,0x557799);step("complete cancel or error status");
    app_close(a);step("serial closes");wm_end();
}
static void row_orbz(unsigned m)
{
    row_name="fx-orbz shell stack"; wm_begin(m,1);
    d.sh.cfg.taskbar_top=1;
    int v=wm_v3_window(DESK_V3_POPUP,-1,0,0,d.width,d.height); assert(v>=0);
    desk_focus(&d,v);desk_v3_restack(&d);step("full screen hides both bars and Start");
    assert(!desk_taskbar_above(&d,v) && !desk_start_contains(&d,40,15) && desk_hit(&d,40,15)==v);
    int dialog=wm_v3_window(DESK_V3_OVERLAPPED|DESK_V3_NOICON,v,140,120,240,140);assert(dialog>=0);
    desk_focus(&d,dialog);desk_v3_restack(&d);step("owned installer dialog keeps full screen above shell");
    assert(!desk_taskbar_above(&d,v) && !desk_caption_icon_box(&d,&d.clients[dialog]).w);
    desk_taskbar_raise(&d);step("foreground shell owns the whole Start artwork");
    assert(desk_start_contains(&d,40,15));
    wm_v3_close(dialog);desk_focus(&d,v);step("return to full screen");
    wm_v3_place_at(v,30,0,100,100,0);d.sh.cfg.taskbar_top=0;
    desk_focus(&d,v);desk_v3_restack(&d);step("partial Start coverage");
    assert(desk_start_contains(&d,15,15) && !desk_start_contains(&d,40,15));
    wm_v3_place_at(v,110,50,100,100,0);step("uncover Start");
    assert(desk_start_contains(&d,40,15));
    wm_end();
}
#include "w32gaps_thread_input_test.inc"
static void (*const rows[])(unsigned)={row_create,row_stretched,row_scroll_overlays,row_move,row_show_hide,row_minimize,
    row_close,row_death,row_activation,row_caption,row_menus,row_tooltip,row_popups,row_switcher,row_internal,row_icons,
    row_fullscreen, row_gfx, row_topbar, row_theme, row_strips, row_lease, row_selection, row_drag,
    row_taskbar_menu, row_arrange, row_minimize_all, row_win_keys, row_caption_icon, row_startup,
    row_move_damaged, row_fault, row_saver, row_find, row_g8_menus, row_input_preferences,
    row_input_text, row_dos_controls, row_printing, row_logon, row_regional, row_disk_tools,
    row_network_tools, row_g18_shortcuts, row_g18_tray, row_power, row_resources,
    row_browser_clipboard_raster, row_dos_clipboard_settings, row_clipboard_owner_display,
    row_power_resume, row_disk_maintenance, row_copy_disk, row_backup, row_blank_media, row_exfat_media,
    row_disk_terminal, row_multimedia, row_run, row_help, row_g26b_network_ui, row_access,
    row_taskbar_customization, row_taskbar_dock, row_taskbar_autohide, row_taskbar_toolbars,
    row_start_custom, row_shell_custom_prompts, row_move_damaged, row_fault, row_saver,
    row_appearance, row_item_appearance, row_effects, row_dpi, row_desktop_themes,
    row_background_browse, row_advanced_fonts, row_fixed_arrange, row_review_content,
    row_icon_sort, row_icon_auto_arrange,
    row_icon_keyboard, row_system_icon_rename, row_wallpaper_change, row_shortcut_wizard, row_icon_metrics,
    row_icon_visibility, row_system_menus, row_desktop_refresh, row_resolution_layout,
    row_icon_drop_targets, row_wallpaper_pattern, row_recovery, row_startup_disk_tools,
    row_g30b_performance, row_g30b_schedule, row_g30b_network, row_g26c_print, row_g26c_download,
    row_g26c_programs, row_g26c_launch_error, row_common_files, row_common_script,
    row_common_folder_rename, row_g27b_statistics, row_g27b_viewer_save, row_g27b_terminal,
    row_g27b_serial, row_protected_saver, row_resume_password,
    row_feedback_native, row_feedback_win32, row_feedback_dos, row_feedback_failure,
    row_feedback_timeout, row_feedback_overlap, row_feedback_precedence, row_q3vise_folder,
    row_logon_locks /* sec-user-04 */, row_drag_layout_chords, row_hidden_create,
    row_desktop_cache_visibility,row_orbz,row_w32gaps_thread_input};
static void wm_rows(unsigned m)
{
    /* WM_ROW=<index> runs one row (the per-row evidence against older code).
     * Integration keeps indexes 0..39; Regional Settings follows at 40. */
    const char *one=getenv("WM_ROW");
    for (unsigned k=0;k<sizeof(rows)/sizeof(*rows);k++) if (!one || (unsigned)atoi(one)==k) rows[k](m);
}
static void wm_dump(void)
{
    fprintf(stderr,"focus=%d levels=%d tooltip=%d switcher=%d notification=%d volume=%d anim=%d drag=%d copy=%d mouse=%d,%d icon_sel=%d\n",
        d.focus,d.sh.levels,d.sh.tooltip,d.sh.switcher,d.sh.notification.active,d.sh.volume_open,d.animation.active,d.drag,d.copy_pending,
        d.mouse_x,d.mouse_y,d.sh.icon_selected);
    fprintf(stderr,"fx-19 band=%d %d,%d-%d,%d dnd=%d menu=%d image=%d,%d,%dx%d kind=%d target=%d buttons=%u icon_drag=%d dragged=%d icons=%d:",d.sh.band,d.sh.band_x0,d.sh.band_y0,
        d.sh.band_x1,d.sh.band_y1,d.sh.dnd.active,d.sh.dnd.menu,d.sh.dnd.image.x,d.sh.dnd.image.y,d.sh.dnd.image.w,d.sh.dnd.image.h,d.sh.dnd.kind,d.sh.dnd.target,d.buttons,d.sh.icon_drag,d.sh.icon_dragged,d.sh.icon_count);
    for (int k=0;k<d.sh.icon_count;k++) fprintf(stderr," [%d %d,%d sel=%d]",k,d.sh.icons[k].box.x,d.sh.icons[k].box.y,d.sh.icons[k].selected);
    fprintf(stderr,"\n");
    fprintf(stderr,"fx-deskopen hold active=%d at_end=%d committed=%d box=%d,%d,%dx%d vram_slot=%d anim kind=%d client=%d launch=%d\n",
        d.animation.hold.active,d.animation.hold.at_end,d.animation.hold.committed,d.animation.hold.box.x,d.animation.hold.box.y,
        d.animation.hold.box.w,d.animation.hold.box.h,d.animation.hold.vram_slot,d.animation.kind,d.animation.client,d.animation.launch);
    fprintf(stderr,"fx-animfluid sprite img=%d %dx%d box=%d,%d,%dx%d alpha=%d shown=%d,%d,%dx%d hold sprite=%d rows=%d\n",d.animation.sprite.img!=NULL,
        d.animation.sprite.img_w,d.animation.sprite.img_h,d.animation.box.x,d.animation.box.y,d.animation.box.w,d.animation.box.h,d.animation.sprite.alpha,
        d.animation.sprite.shown.x,d.animation.sprite.shown.y,d.animation.sprite.shown.w,d.animation.sprite.shown.h,d.animation.hold.sprite,d.animation.hold.rows_commit);
    fprintf(stderr,"cursor shape=%u loaded=%u hw=%d hw_shown=%d dirty=%d shown=%d at=%d,%d v3=%u hidden=%u retry=%u fallbacks=%u\n",d.cursor_shape,d.cursor_loaded,
        d.hw_cursor,d.hw_cursor_shown,d.cursor_dirty,shown,cursor_x,cursor_y,d.v3_cursor_id,d.v3_cursor_hidden,d.hw_cursor_retries,d.hw_cursor_fallbacks);
    for (int l=0;l<d.sh.levels;l++) fprintf(stderr," menu %d kind=%d box=%d,%d,%dx%d\n",l,d.sh.menus[l].kind,
        d.sh.menus[l].box.x,d.sh.menus[l].box.y,d.sh.menus[l].box.w,d.sh.menus[l].box.h);
    for (int k=0;k<DESK_CLIENTS;k++) { const struct desk_client *c=&d.clients[k];
        if (c->channel<0 && !c->internal) continue;
        fprintf(stderr," slot %d win=%d id=%u order=%llu frame=%d,%d,%dx%d min=%d col=%d zoom=%d int=%d v=%u pix=%d spawn=%d await=%d closing=%d unresp=%d title=%s stack=%u/%llu style=%u info=%ux%u owner=%u\n",
            k,c->window,c->window_id,(unsigned long long)c->order,c->frame.x,c->frame.y,c->frame.w,c->frame.h,c->minimized,c->collapsed,c->zoomed,
            c->internal,c->version,c->pixels!=NULL,c->spawn_pending,c->awaiting_frame,c->closing,c->unresponsive,c->title,
            d.stack_window[k],(unsigned long long)d.stack_order[k],c->v3_style,c->info.width,c->info.height,c->owner_id); }
}
static void report(int sig)
{ (void)sig; fprintf(stderr,"aborted in mode %s at %s\n",wm_names[wm_mode],step_name); wm_dump(); signal(SIGABRT,SIG_DFL); }
#ifndef WM_NO_MAIN
#include "layout_wire_test.inc"
int main(int argc, char **argv)
{
    signal(SIGABRT,report);
    setvbuf(stdout,NULL,_IONBF,0);
    if (argc==3 && !strcmp(argv[1],"--layout-wire")) { layout_wire_export(argv[2]); return 0; }
    unsigned runs=argc>1 ? (unsigned)atoi(argv[1]) : 8;
    int only=argc>2 ? atoi(argv[2]) : -1;
    (void)command_redraw; (void)covered_scenario; (void)restack_scenario; (void)internal_scenario; (void)native_topmost_scenario; (void)fuzz; (void)wm_shell;
    const char *rows_only=getenv("WM_ROWS_ONLY");
    const char *mode_only=getenv("WM_MODE");
    for (unsigned m=0;m<WM_MODES;m++) {
        if (mode_only && (unsigned)atoi(mode_only)!=m) continue;
        if (only<0) { wm_rows(m); printf("fx-15 %s: every row of the window-manager model identical to a full redraw\n",wm_names[m]); }
        if (rows_only) continue;
        for (unsigned run=0;run<runs;run++) if (only<0 || (unsigned)only==run) wm_fuzz(m,run);
        printf("fx-15 %s: %u randomized sequences identical to a full redraw\n",wm_names[m],runs);
    }
    printf("fx-15b fx-19 states compared: band=%u drag=%u files_drag=%u drag_menu=%u drop_highlight=%u multi_selection=%u frames\n",
           seen_band,seen_drag,seen_files_drag,seen_drag_menu,seen_drop_lit,seen_multi);
    printf("PASS fx-15 window model: %u frames identical to a full redraw\n",wm_frames);
    return 0;
}

#endif
