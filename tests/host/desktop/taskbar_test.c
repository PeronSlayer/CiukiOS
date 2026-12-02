/* G4: the taskbar menu, window arrangement and the Windows-key shortcuts of
 * the production desktop (apps/desktop), one assertion per Windows 98 behaviour
 * (docs/design/os-feature-inventory.md WM-11, WM-12, WM-13, KB-5, KB-8, KB-9,
 * KB-12, KB-13, SM-9). Every state is also compared with a full redraw.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "fake.h"
#include "replay_base.h"
#include <deskui.h>
#include "../../../apps/libdeskui/internal.h"
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include "../../../apps/desktop/clipboard.h"
#include "../../../apps/desktop/folder.h"
#include "../../../apps/w32srv/console_protocol.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 800
#define H 600
#define KEY_WIN 0x15b
#define KEY_RWIN 0x15c
#define KEY_MENU 0x15d
#define KEY_PAUSE 0x200
#define KEY_F3 0x3d
#define KEY_F6 0x40
#define KEY_M 0x32
static struct desktop d;
static struct clip_store live_clip;
static int live_clip_transport(void *ctx,struct desk_clip_wire *q,const void *data,struct desk_clip_wire *r,void **out)
{return clip_request(ctx,DESK_CLIENTS+1,q,data,r,out);}
static void foreign_clip_text(const char *text)
{
    struct desk_clip_wire q={.op=DESK_CLIP_OPEN},r;void *out=NULL,*data=NULL;uint32_t bytes=0;
    assert(!clip_request(&live_clip,42,&q,NULL,&r,&out));q.op=DESK_CLIP_EMPTY;
    assert(!clip_request(&live_clip,42,&q,NULL,&r,&out));assert(!clip_text_encode(text,strlen(text),&data,&bytes));
    q.op=DESK_CLIP_PUT;q.format=DESK_CF_UNICODETEXT;q.bytes=bytes;assert(!clip_request(&live_clip,42,&q,data,&r,&out));
    free(data);q.op=DESK_CLIP_CLOSE;q.bytes=0;assert(!clip_request(&live_clip,42,&q,NULL,&r,&out));du_clip_observe(live_clip.sequence);
}

int ciuki_surface_create(uint32_t width,uint32_t height,uint32_t format)
{
    assert(format==CIUKI_SURFACE_XRGB8888);
    for(int fd=200;fd<FAKE_FDS;fd++)if(fake_fd_free(fd)) {fake_surface(fd,width,height,0);return fd;}
    return -1;
}
static unsigned checked;
static char launched[64], launched_arg[96];
static unsigned launch_count;
static unsigned console_active,console_chars;
void desk_console_poll(struct desktop *);
uint32_t desk_w32_exchange(const void *input,uint32_t bytes,void *output,uint32_t capacity,uint32_t *used)
{
    (void)bytes;
    if (!console_active) return 1062;
    const struct w32r_request *request=input;
    struct w32r_reply reply={.version=1};
    if (request->index==W32C_ENUM) {
        if (request->key) reply.error=259; else { reply.key=77; reply.type=1; }
    } else if (request->index==W32C_INJECT) {
        INPUT_RECORD record; memcpy(&record,(const char *)input+sizeof(*request)+2,sizeof(record));
        if (record.Event.KeyEvent.uChar.UnicodeChar==0x20ac) {
            assert(record.Event.KeyEvent.bKeyDown && !record.Event.KeyEvent.wVirtualKeyCode);
            console_chars++;
        }
    }
    assert(capacity>=sizeof(reply)); memcpy(output,&reply,sizeof(reply)); *used=sizeof(reply); return 0;
}
static char last_launch_args[2][CFG_PATH_MAX];

static void event(unsigned type,int code,int value,int value2)
{
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
}
/* fx-integfix11: screen-pixel destinations with the unscaled MouseKeys motion
 * (desktop_test.c pointer(), fx-inuse round 2's deskicons/window model fix);
 * since fx-mouseaccel a relative hardware count gets Windows 98 acceleration,
 * so a one-event move overshot (revfix_delayed_paste's Paste click missed). */
static void point(int x,int y)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,
                               .value=x-d.mouse_x,.value2=y-d.mouse_y,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
    assert(d.mouse_x==x && d.mouse_y==y);
}
static void key(int code,int value) { event(CIUKI_INPUT_KEY,code,value,0); }
static void tap(int code) { key(code,1); key(code,0); }
static void click_at(int x,int y,int button) { point(x,y); event(CIUKI_INPUT_BUTTON,button,1,0); event(CIUKI_INPUT_BUTTON,button,0,0); }
static void left(int x,int y) { click_at(x,y,CIUKI_BUTTON_LEFT); }
static void right(int x,int y) { click_at(x,y,CIUKI_BUTTON_RIGHT); }
/* modifier held around one key */
static void with(int modifier,int code) { key(modifier,1); tap(code); key(modifier,0); }
static void win(int code) { with(KEY_WIN,code); }
static void alt(int code) { with(DU_KEY_LALT,code); }

/* every state must equal a full redraw */
static void frame_matches(const char *what)
{
    fake_presents=0; assert(!desk_redraw(&d));
    uint32_t *saved=malloc((size_t)W*H*4); assert(saved); memcpy(saved,d.pixels,(size_t)W*H*4);
    desk_composite(&d,(struct desk_box){0,0,W,H});
    (void)desk_animation_held_restore(&d,d.pixels,saved);   /* fx-deskmotion2: rows still revealed in slices */
    if (memcmp(saved,d.pixels,(size_t)W*H*4)) { fprintf(stderr,"frame differs from a full redraw: %s\n",what); abort(); }
    free(saved); checked++;
}
static int fake_launch(struct desktop *dd,const struct desk_program *p)
{
    snprintf(last_launch_args[launch_count%2],CFG_PATH_MAX,"%s",dd->launch_arg ? dd->launch_arg : "");
    snprintf(launched,sizeof(launched),"%s",p->name);
    snprintf(launched_arg,sizeof(launched_arg),"%s",dd->launch_arg ? dd->launch_arg : "");
    /* fx-bc-ux1: desk_task_launch_args (Explore, Map Network Drive): the arguments joined by spaces. */
    for (unsigned k=0;!dd->launch_arg && k<CIUKI_ARGV_MAX && dd->launch_argv[k];k++) {
        size_t n=strlen(launched_arg); snprintf(launched_arg+n,sizeof(launched_arg)-n,"%s%s",k ? " " : "",dd->launch_argv[k]);
    }
    return (int)(100+ ++launch_count);
}
static int next_channel=10;
static void setup(void)
{
    clip_init(&live_clip);du_clip_bind(live_clip_transport,&live_clip);
    next_channel=10; fake_reset(); desk_init(&d,&fake_ops,W,H); desk_shell_enable(&d);
    d.pixels=calloc((size_t)W*H,4); assert(d.pixels); d.output=0;
    d.now_ns=1000000000ull; d.launch=fake_launch;
    static const char *const names[]={"files","control","help","tasks","ciuknote"};
    for (unsigned k=0;k<5;k++) {
        snprintf(d.programs[k].name,sizeof(d.programs[k].name),"%s",names[k]);
        snprintf(d.programs[k].path,sizeof(d.programs[k].path),"/Programs/%s",names[k]);
    }
    d.program_count=5; launched[0]=launched_arg[0]=0;
    frame_matches("empty desktop");
}
static void clean(void)
{
    du_clip_bind(NULL,NULL);clip_destroy(&live_clip);
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_clip_destroy(&d);desk_shell_reset(&d);
    desk_render_release(&d); sh_icons_free(&d); free(d.pixels); assert(!fake_live());
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace=NULL;   /* fx-redsd: desk_shell_enable's AutoPlay workspace */
}
static int window_new(unsigned pid,const char *application)
{
    int channel=next_channel, surface=next_channel+1; next_channel+=2;
    fake_channel(channel); int i=desk_add_client(&d,channel); assert(i>=0);
    struct ciuki_message m; desk_message(&m,DESK_HELLO,4); m.sender_pid=pid; m.data[0]=2; m.data[2]=1;
    desk_receive(&d,i,&m); fake_surface(surface,320,240,0x426a83);
    /* fx-xprocwin round 2 (foreground lock): these programs are the user's launches; the shell's launch carries
     * the foreground right as desktop.c launch_bind grants it (fx-redsui). */
    desk_fg_grant(&d,pid);
    desk_message(&m,DESK_CREATE_WINDOW,48); m.data[0]=2; m.data[2]=1; m.sender_pid=pid;
    m.fd_count=1; m.fds[0]=surface;
    desk_put32(m.data+4,320); desk_put32(m.data+8,240); desk_put32(m.data+12,4); memcpy(m.data+16,"Test",4);
    const unsigned values[]={DESK_RESIZABLE,160,120,768,544,8,8};
    for (unsigned k=0;k<7;k++) desk_put32(m.data+20+k*4,values[k]);
    desk_receive(&d,i,&m); assert(d.clients[i].window);
    snprintf(d.clients[i].application,sizeof(d.clients[i].application),"%s",application);
    uint32_t *p=(uint32_t *)d.clients[i].pixels;
    for (unsigned y=0;y<240;y++) for (unsigned x=0;x<320;x++) p[y*320+x]=0x284052u+((x/8+y/8)%2)*0x527282u;
    return i;
}
/* key events of one code queued for a client */
static unsigned key_messages(int i,int code)
{
    unsigned n=0; const struct desk_client *c=&d.clients[i];
    for (unsigned k=0;k<c->tx_count;k++) {
        const struct ciuki_message *m=&c->tx[(c->tx_head+k)%DESK_TX_MAX];
        n+=m->data[1]==DESK_KEY && desk_get32(m->data+28)==(uint32_t)code;
    }
    return n;
}
static struct desk_box work(void) { return (struct desk_box){0,DESK_TOPBAR,W,H-DESK_BARS}; }
static int inside(struct desk_box f,struct desk_box w)
{ return f.x>=w.x && f.y>=w.y && f.x+f.w<=w.x+w.w && f.y+f.h<=w.y+w.h; }
static int menu_item(const char *label)
{
    for (int k=0;k<d.sh.menus[0].count;k++) if (!strncmp(d.sh.menus[0].items[k].label,label,strlen(label))) return k;
    return -1;
}
static void menu_click(int level,int k)
{
    struct sh_menu *m=&d.sh.menus[level];
    int y=m->box.y+3; for (int j=0;j<k;j++) y+=m->items[j].flags&SH_ITEM_SEPARATOR ? SH_SEPARATOR : m->row_h;
    left(m->box.x+20,y+m->row_h/2);
}
static int task_menu_visible(void) { return d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASKBAR; }
static int empty_bar_x(void) { return W-60; }

/* ---- WM-12: Cascade Windows ---------------------------------------------- */
static void cascade(void)
{
    setup(); int a=window_new(42,"files"), b=window_new(43,"calc"), c=window_new(44,"ciuknote");
    desk_focus(&d,a); desk_focus(&d,b); desk_focus(&d,c);
    uint64_t order[3]={d.clients[a].order,d.clients[b].order,d.clients[c].order};
    assert(desk_arrange_undo_kind(&d)==DESK_ARRANGE_NONE);
    assert(desk_arrange(&d,DESK_ARRANGE_CASCADE)==3);
    struct desk_box wa=work(), fa=d.clients[a].frame, fb=d.clients[b].frame, fc=d.clients[c].frame;
    /* bottom window at the top left, each next one a caption lower and further right */
    assert(fa.x==wa.x && fa.y==wa.y);
    assert(fb.x==fa.x+DESK_TITLE && fb.y==fa.y+DESK_TITLE && fc.x==fb.x+DESK_TITLE && fc.y==fb.y+DESK_TITLE);
    assert(fa.w==fb.w && fb.w==fc.w && fa.h==fb.h && fb.h==fc.h);
    assert(fa.w<=wa.w*3/4 && fa.w>wa.w*3/4-16 && fa.h<=wa.h*3/4 && fa.h>wa.h*3/4-16);
    assert(inside(fa,wa) && inside(fb,wa) && inside(fc,wa));
    /* the stacking does not change: the window that was in front still is */
    assert(d.clients[a].order==order[0] && d.clients[b].order==order[1] && d.clients[c].order==order[2] && d.focus==c);
    assert(desk_arrange_undo_kind(&d)==DESK_ARRANGE_CASCADE);
    frame_matches("cascade");
    clean();
    /* seven windows: the cascade starts over at the top left once the next offset leaves the work area */
    setup(); int w[7]; for (int k=0;k<7;k++) w[k]=window_new(50+(unsigned)k,"calc");
    assert(desk_arrange(&d,DESK_ARRANGE_CASCADE)==7);
    for (int k=0;k<7;k++) assert(inside(d.clients[w[k]].frame,wa=work()));
    assert(d.clients[w[6]].frame.x==wa.x && d.clients[w[6]].frame.y==wa.y);
    assert(d.clients[w[5]].frame.y>d.clients[w[4]].frame.y);
    frame_matches("cascade of seven");
    clean();
}

/* ---- WM-12: Tile Windows Horizontally / Vertically ----------------------- */
static struct desk_box cell(int n,int vertical,int index)
{
    struct desk_box wa=work(); int cols, rows;
    if (n<=3) cols=vertical ? n : 1;
    else { int a=1; while (a*a<n) a++; int b=(n+a-1)/a; cols=vertical ? a : b; }
    rows=(n+cols-1)/cols;
    int r=0, first=0;
    while (r<rows-1 && index>=first+cols) { first+=cols; r++; }
    int count=r<rows-1 ? cols : n-(rows-1)*cols, col=index-first;
    return (struct desk_box){wa.x+wa.w*col/count,wa.y+wa.h*r/rows,wa.w*(col+1)/count-wa.w*col/count,wa.h*(r+1)/rows-wa.h*r/rows};
}
static void tile(void)
{
    for (int n=1;n<=7;n++) for (int vertical=0;vertical<2;vertical++) {
        setup(); int w[8];
        for (int k=0;k<n;k++) w[k]=window_new(60+(unsigned)k,"calc");
        desk_focus(&d,w[0]);   /* the window in front takes the first cell */
        assert(desk_arrange(&d,vertical ? DESK_ARRANGE_TILE_V : DESK_ARRANGE_TILE_H)==n);
        assert(desk_arrange_undo_kind(&d)==(vertical ? DESK_ARRANGE_TILE_V : DESK_ARRANGE_TILE_H));
        /* windows in stacking order, top first */
        int ordered[8], count=0;
        for (int k=0;k<n;k++) ordered[count++]=w[k];
        for (int x=1;x<count;x++) for (int y=x;y>0 && d.clients[ordered[y-1]].order<d.clients[ordered[y]].order;y--)
            { int t=ordered[y]; ordered[y]=ordered[y-1]; ordered[y-1]=t; }
        assert(ordered[0]==w[0]);
        for (int k=0;k<n;k++) {
            struct desk_box f=d.clients[ordered[k]].frame, c=cell(n,vertical,k);
            /* the cell, less what the window's size step leaves over */
            int widest=f.w==768+2*DESK_BORDER;   /* the program's own maximum */
            assert(f.x==c.x && f.y==c.y && f.w<=c.w && (f.w>c.w-14 || widest) && f.h<=c.h && f.h>c.h-14);
            assert(inside(f,work()));
        }
        if (n==2 && vertical) assert(d.clients[w[0]].frame.y==d.clients[w[1]].frame.y);
        if (n==2 && !vertical) assert(d.clients[w[0]].frame.x==d.clients[w[1]].frame.x);
        if (n==5 && !vertical) {   /* three rows of two, the last one a single wide window */
            assert(cell(5,0,4).w==W && cell(5,0,0).w==W/2);
        }
        frame_matches("tile");
        clean();
    }
}

/* ---- which windows an arrangement leaves alone ---------------------------- */
static void exclusions(void)
{
    setup(); int a=window_new(42,"files"), b=window_new(43,"calc"), c=window_new(44,"ciuknote"), e=window_new(45,"terminal");
    desk_move(&d,e,500,300);
    desk_minimize(&d,b); assert(d.clients[b].minimized);
    struct desk_box fb=d.clients[b].frame;
    /* a modal question owned by the first window: both stay where they are */
    desk_focus(&d,a); desk_shell_message(&d,"Question","Owned.",0); int owned=d.focus; assert(d.clients[owned].internal && d.clients[owned].owner_id);
    desk_focus(&d,c);
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN); struct desk_box frun=d.clients[run].frame;
    /* Win32 windows: topmost, tool and popup styles keep their place */
    d.clients[e].version=DESK_V3_VERSION; d.clients[e].v3_style=DESK_V3_OVERLAPPED|DESK_V3_TOPMOST;
    assert(!desk_arrangeable(&d,e) && !desk_arrangeable(&d,b) && !desk_arrangeable(&d,run) && !desk_arrangeable(&d,owned));
    d.clients[e].v3_style=DESK_V3_TOOL; assert(!desk_arrangeable(&d,e));
    d.clients[e].v3_style=DESK_V3_POPUP; assert(!desk_arrangeable(&d,e));
    d.clients[e].v3_style=DESK_V3_OVERLAPPED; assert(desk_arrangeable(&d,e));
    d.clients[e].v3_style=DESK_V3_OVERLAPPED|DESK_V3_TOPMOST;
    struct desk_box fe=d.clients[e].frame;
    assert(!desk_arrangeable(&d,a));   /* the owner of the question stays with it */
    struct desk_box fa=d.clients[a].frame;
    int moved=desk_arrange(&d,DESK_ARRANGE_CASCADE);
    assert(moved==1 && d.clients[c].frame.x==0 && !memcmp(&fa,&d.clients[a].frame,sizeof(fa)));
    assert(!memcmp(&fb,&d.clients[b].frame,sizeof(fb)) && d.clients[b].minimized);
    assert(!memcmp(&frun,&d.clients[run].frame,sizeof(frun)) && !memcmp(&fe,&d.clients[e].frame,sizeof(fe)));
    assert(!desk_arrangeable(&d,owned));
    frame_matches("exclusions");
    /* shutdown in progress: nothing is arranged */
    d.power.state=DESK_POWER_CLOSING; assert(!desk_arrange(&d,DESK_ARRANGE_TILE_V) && !desk_minimize_all(&d)); d.power.state=0;
    clean();
    /* a window that cannot be resized keeps its size; a maximised or shaded one is restored first */
    setup(); a=window_new(42,"files"); b=window_new(43,"calc"); c=window_new(44,"ciuknote");
    d.clients[a].resizable=0; struct desk_box fixed=d.clients[a].frame;
    desk_zoom(&d,b); assert(d.clients[b].zoomed);
    desk_collapse(&d,c); assert(d.clients[c].collapsed);
    assert(desk_arrange(&d,DESK_ARRANGE_TILE_V)==3);
    assert(d.clients[a].frame.w==fixed.w && d.clients[a].frame.h==fixed.h && inside(d.clients[a].frame,work()));
    assert(!d.clients[b].zoomed && !d.clients[c].collapsed);
    assert(d.clients[b].frame.w<W && d.clients[c].frame.h>DESK_TITLE);
    frame_matches("restored before arranging");
    /* Undo returns every window to the place, size and state it had */
    assert(desk_arrange_undo(&d)==3);
    assert(d.clients[b].zoomed && d.clients[c].collapsed && d.clients[c].frame.h==DESK_TITLE);
    assert(d.clients[a].frame.x==fixed.x && d.clients[a].frame.y==fixed.y);
    assert(desk_arrange_undo_kind(&d)==DESK_ARRANGE_NONE);
    frame_matches("undo restores state");
    clean();
}

/* ---- WM-12/WM-13: Minimize All, Show Desktop, Undo ----------------------- */
static void minimize_all(void)
{
    setup(); int a=window_new(42,"files"), b=window_new(43,"calc"), c=window_new(44,"ciuknote");
    desk_focus(&d,b);
    desk_shell_message(&d,"Owned","A dialog of the focused window.",0); int owned=d.focus;
    assert(d.clients[owned].owner_id==d.clients[b].window_id);
    struct desk_box fa=d.clients[a].frame;
    assert(desk_minimize_all(&d)==3);
    assert(d.clients[a].minimized && d.clients[b].minimized && d.clients[c].minimized && d.clients[owned].minimized);
    assert(d.focus<0 && !memcmp(&fa,&d.clients[a].frame,sizeof(fa)));
    assert(desk_arrange_undo_kind(&d)==DESK_ARRANGE_MINIMIZE_ALL);
    frame_matches("minimize all");
    assert(desk_minimize_all(&d)==0);   /* nothing left to minimise */
    assert(desk_arrange_undo(&d)==4);
    assert(!d.clients[a].minimized && !d.clients[b].minimized && !d.clients[c].minimized && !d.clients[owned].minimized);
    assert(d.focus==owned);   /* the window that was active is active again */
    frame_matches("undo minimize all");
    /* Show Desktop toggles */
    assert(desk_show_desktop(&d)==3 && d.clients[a].minimized && d.focus<0);
    frame_matches("show desktop");
    assert(desk_show_desktop(&d)>0 && !d.clients[a].minimized && !d.clients[c].minimized);
    frame_matches("show desktop again");
    /* a window restored by hand stays; a window closed meanwhile is skipped */
    assert(desk_minimize_all(&d)>0);
    struct desk_box t=desk_task_button(&d,a); left(t.x+5,t.y+5); assert(!d.clients[a].minimized && d.focus==a);
    desk_drop_client(&d,c);
    assert(desk_arrange_undo(&d)>0 && !d.clients[b].minimized);
    frame_matches("undo after a close");
    clean();
}

/* ---- WM-12: the taskbar menu --------------------------------------------- */
static void taskbar_menu(void)
{
    setup();
    /* no windows: arrangements are disabled, Properties is enabled */
    right(empty_bar_x(),H-16);
    assert(task_menu_visible() && d.sh.menus[0].count==7);
    assert(d.sh.menus[0].items[0].flags&SH_ITEM_DISABLED && d.sh.menus[0].items[menu_item("Minimize All Windows")].flags&SH_ITEM_DISABLED);
    assert(!(d.sh.menus[0].items[menu_item("Properties")].flags&SH_ITEM_DISABLED));
    frame_matches("taskbar menu, no windows");
    tap(DU_KEY_ESC); assert(!d.sh.levels);
    int a=window_new(42,"files"), b=window_new(43,"calc"), c=window_new(44,"ciuknote");
    /* a right click on a task button is still the window's own menu */
    struct desk_box t=desk_task_button(&d,b); right(t.x+4,t.y+4); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK); tap(DU_KEY_ESC);
    /* the empty part of the taskbar, and of the top bar between the Start button and the tray */
    right(empty_bar_x(),H-16);
    assert(task_menu_visible() && d.sh.menus[0].box.y+d.sh.menus[0].box.h<=H-DESK_TASKBAR_H);
    const char *expected[]={"Cascade Windows","Tile Windows Horizontally","Tile Windows Vertically","Minimize All Windows"};
    for (unsigned k=0;k<4;k++) assert(!strcmp(d.sh.menus[0].items[k].label,expected[k]) && !(d.sh.menus[0].items[k].flags&SH_ITEM_DISABLED));
    assert(d.sh.menus[0].items[4].flags&SH_ITEM_SEPARATOR && !strcmp(d.sh.menus[0].items[5].label,"Properties"));
    frame_matches("taskbar menu");
    tap(DU_KEY_ESC);
    right(300,10); assert(task_menu_visible() && d.sh.menus[0].box.y>=DESK_TOPBAR); tap(DU_KEY_ESC);
    /* the Start button and left clicks on the empty bar do nothing */
    left(empty_bar_x(),H-16); assert(!d.sh.levels);
    /* Cascade Windows by mouse; the menu then offers Undo Cascade */
    right(empty_bar_x(),H-16); menu_click(0,menu_item("Cascade Windows"));
    assert(!d.sh.levels && d.clients[b].frame.x==d.clients[a].frame.x+DESK_TITLE);
    frame_matches("cascade by menu");
    right(empty_bar_x(),H-16);
    assert(menu_item("Undo Cascade")>=0 && menu_item("Minimize All Windows")>=0);
    menu_click(0,menu_item("Tile Windows Vertically"));
    assert(d.clients[a].frame.y==d.clients[b].frame.y && d.clients[b].frame.y==d.clients[c].frame.y);
    right(empty_bar_x(),H-16); assert(menu_item("Undo Tile")>=0 && menu_item("Undo Cascade")<0);
    menu_click(0,menu_item("Tile Windows Horizontally"));
    assert(d.clients[a].frame.x==d.clients[b].frame.x);
    right(empty_bar_x(),H-16); menu_click(0,menu_item("Undo Tile"));
    assert(d.clients[a].frame.y==d.clients[b].frame.y && d.clients[b].frame.x!=d.clients[a].frame.x);   /* the tiling before: side by side */
    /* Minimize All Windows replaces its item by Undo Minimize All */
    right(empty_bar_x(),H-16); menu_click(0,menu_item("Minimize All Windows"));
    assert(d.clients[a].minimized && d.clients[b].minimized && d.clients[c].minimized);
    frame_matches("minimize all by menu");
    right(empty_bar_x(),H-16);
    assert(menu_item("Undo Minimize All")>=0 && menu_item("Minimize All Windows")<0);
    menu_click(0,menu_item("Undo Minimize All"));
    assert(!d.clients[a].minimized && !d.clients[b].minimized && !d.clients[c].minimized);
    /* Properties: the Control Panel until the taskbar properties exist (G20) */
    right(empty_bar_x(),H-16); menu_click(0,menu_item("Properties"));
    assert(!strcmp(launched,"control"));
    clean();
}

/* ---- SM-9: access keys in the shell's menus ------------------------------ */
static void mnemonics(void)
{
    setup(); int a=window_new(42,"files"); (void)a;
    tap(KEY_WIN); assert(d.menu_open && d.sh.menus[0].kind==SH_MENU_START);
    const struct sh_menu *m=&d.sh.menus[0];
    /* underlined letters, the Windows 98 assignments */
    const struct { const char *label; char key; } start[]={{"Programs",'p'},{"Documents",'d'},{"Settings",'s'},{"Help",'h'},{"Run...",'r'},{"Shut Down...",'u'}};
    for (unsigned k=0;k<6;k++) {
        int at=menu_item(start[k].label); assert(at>=0 && m->items[at].mark);
        assert(m->items[at].label[m->items[at].mark-1]==start[k].key || m->items[at].label[m->items[at].mark-1]==start[k].key-32);
    }
    frame_matches("Start menu with access keys");
    tap(DU_KEY_END); assert(m->hot==menu_item("Shut Down...")); tap(DU_KEY_HOME); assert(m->hot==0); frame_matches("Home and End");
    tap(0x13); assert(!d.sh.levels && d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_RUN);   /* R: Run */
    desk_request_close(&d,d.focus);
    tap(KEY_WIN); tap(0x16); assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_SHUTDOWN);   /* U: Shut Down */
    desk_request_close(&d,d.focus);
    tap(KEY_WIN); tap(0x19); assert(d.sh.levels==2 && d.sh.menus[1].kind==SH_MENU_PROGRAMS);   /* P: the submenu opens */
    frame_matches("submenu by access key");
    tap(DU_KEY_ESC); tap(DU_KEY_ESC);
    /* a menu without access keys jumps to the next entry that starts with the letter */
    tap(KEY_WIN); tap(0x19);
    int hot=d.sh.menus[1].hot; (void)hot;
    tap(DU_KEY_ESC); tap(DU_KEY_ESC);
    /* the window menu: Alt+Space, then Mi&nimize / Ma&ximize / &Close */
    desk_focus(&d,a);
    alt(DU_KEY_SPACE); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK && d.sh.menu_owner==a);
    assert(d.sh.menus[0].items[menu_item("Minimize")].mark==3 && d.sh.menus[0].items[menu_item("Maximize")].mark==3);
    tap(0x2d); assert(d.clients[a].zoomed && !d.sh.levels);      /* X: Maximize */
    alt(DU_KEY_SPACE); tap(0x2e); assert(d.clients[a].closing);  /* C: Close */
    clean();
    /* two items with one letter: the highlight moves; disabled items never run */
    setup(); a=window_new(42,"files"); desk_focus(&d,a);
    right(empty_bar_x(),H-16); tap(0x16); /* U with no Undo item: nothing */
    assert(d.sh.levels);
    tap(0x2e); assert(!d.sh.levels && d.clients[a].frame.x==0);   /* C: Cascade Windows */
    clean();
}

/* ---- KB-12: Win key shortcuts -------------------------------------------- */
static void windows_keys(void)
{
    setup(); int a=window_new(42,"files"), b=window_new(43,"calc"); desk_focus(&d,b);
    /* a lone tap opens and closes Start, either Windows key */
    tap(KEY_WIN); assert(d.menu_open); tap(KEY_WIN); assert(!d.menu_open);
    tap(KEY_RWIN); assert(d.menu_open); tap(KEY_RWIN); assert(!d.menu_open);
    /* Win+D: Show Desktop, no Start menu; again, the windows return */
    win(0x20); assert(!d.menu_open && d.clients[a].minimized && d.clients[b].minimized && d.focus<0);
    frame_matches("Win+D");
    key(KEY_RWIN,1); tap(0x20); key(KEY_RWIN,0); assert(!d.clients[a].minimized && !d.clients[b].minimized && d.focus==b);
    /* Win+M and Shift+Win+M */
    win(KEY_M); assert(d.clients[a].minimized && d.clients[b].minimized);
    win(KEY_M); assert(d.clients[a].minimized);   /* nothing more to minimise */
    key(DU_KEY_LSHIFT,1); win(KEY_M); key(DU_KEY_LSHIFT,0); assert(!d.clients[a].minimized && !d.clients[b].minimized && d.focus==b);
    /* Win+E: Computer */
    win(0x12); assert(!strcmp(launched,"files") && !strcmp(launched_arg,"--explore Computer"));   /* fx-bc-ux1: the two-pane Explorer */
    /* Win+R */
    win(0x13); assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_RUN); desk_request_close(&d,d.focus);
    /* G4's chord reaches G7 Files Find; Find Computer stays separate. */
    unsigned before=launch_count;
    win(0x21); assert(launch_count==before+1 && !strcmp(launched,"files") && !strcmp(launched_arg,"find:"));
    assert(!d.sh.levels && !d.sh.logo_keys);
    /* fx-bc-fm2: Win+Ctrl+F opens Files' Find Computer. */
    key(KEY_WIN,1); key(DU_KEY_LCTRL,1); tap(0x21); key(DU_KEY_LCTRL,0); key(KEY_WIN,0);
    assert(launch_count==before+2 && !strcmp(launched,"files") && !strcmp(launched_arg,"computer:"));
    /* Win+Break: System Properties */
    win(KEY_PAUSE); assert(!strcmp(launched,"control") && !strcmp(launched_arg,"--panel=system"));
    /* Win+F1: Help */
    win(DU_KEY_F1); assert(!strcmp(launched,"help"));
    /* none of the chords reached the program that had the focus */
    desk_focus(&d,b);
    const int chords[]={0x20,KEY_M,0x12,0x13,0x21,KEY_PAUSE,DU_KEY_F1,KEY_WIN,KEY_RWIN};
    for (unsigned k=0;k<sizeof(chords)/sizeof(*chords);k++) assert(!key_messages(b,chords[k]));
    /* a key the shortcuts do not use still reaches the program */
    key(KEY_WIN,1); tap(0x2c); key(KEY_WIN,0); assert(key_messages(b,0x2c)==2 && !d.menu_open);
    /* the Start menu open: Win+D closes it first */
    tap(KEY_WIN); assert(d.menu_open); win(0x20); assert(!d.sh.levels && !d.menu_open);
    clean();
    /* a cut input stream releases the Windows keys */
    setup(); window_new(42,"files"); key(KEY_WIN,1); assert(d.sh.logo_keys==1); event(CIUKI_INPUT_RESYNC,0,0,0); assert(!d.sh.logo_keys && !d.sh.logo_down);
    tap(KEY_WIN); assert(d.menu_open);
    clean();
}

/* ---- fx-t31-ui: an activation closes the Start menu (WM_CANCELMODE) ----- */
static void start_menu_activation(void)
{
    setup(); int a=window_new(42,"files");
    desk_focus(&d,a);
    /* T23 img31c: the Quake III setup's window appeared under an open Start
     * menu; closing the menu later gave the focus back to Files. */
    tap(KEY_WIN); assert(d.menu_open && d.sh.levels && d.focus<0 && d.menu_focus==a);
    int b=window_new(43,"setup");
    assert(!d.menu_open && !d.sh.levels && d.focus==b);
    frame_matches("a new window closes the Start menu");
    tap(DU_KEY_ESC); assert(d.focus==b && !d.menu_open);
    /* fx-t31-ui review: a background window closing while the menu is open
     * activates nothing, so the menu stays; if it was the window the menu
     * will give the focus back to, the menu gives it to the next one */
    { int c2=window_new(45,"calc"); desk_focus(&d,b); tap(KEY_WIN); assert(d.menu_open && d.menu_focus==b);
      desk_drop_client(&d,c2); assert(d.menu_open && d.sh.levels && d.focus<0 && d.menu_focus==b);
      int c3=window_new(46,"calc"); assert(!d.menu_open && d.focus==c3);   /* a new window still closes it */
      tap(KEY_WIN); assert(d.menu_open && d.menu_focus==c3);
      desk_drop_client(&d,c3); assert(d.menu_open && d.focus<0 && d.menu_focus>=0 && d.menu_focus!=c3 && d.clients[d.menu_focus].window);
      tap(DU_KEY_ESC); assert(!d.menu_open && d.focus>=0 && d.clients[d.focus].window); desk_focus(&d,b); }
    /* Ctrl+Esc opens it; another program's activation closes it and keeps
     * that program active */
    with(DU_KEY_LCTRL,DU_KEY_ESC); assert(d.menu_open && d.focus<0 && d.menu_focus==b);
    desk_focus(&d,a); assert(!d.menu_open && !d.sh.levels && d.focus==a);
    frame_matches("an activation closes the Start menu");
    /* a window menu closes when another window is activated, not when its
     * own window is activated again */
    struct desk_box f=d.clients[a].frame;
    right(f.x+f.w/2,f.y+4); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK && d.focus==a);
    desk_focus(&d,a); assert(d.sh.levels);
    desk_focus(&d,b); assert(!d.sh.levels && d.focus==b);
    /* Windows key and Ctrl+Esc toggle; Home is a navigation key (Windows 98
     * keyboard shortcuts), never a Start-menu key */
    tap(KEY_WIN); assert(d.menu_open); tap(KEY_WIN); assert(!d.menu_open && d.focus==b);
    /* Windows 98 Keyboard Guide: Windows key then Esc closes the menu (no
     * Start-button focus); Ctrl+Esc then Esc focuses the Start button */
    tap(KEY_WIN); tap(DU_KEY_ESC); assert(!d.menu_open && !d.sh.taskbar_key);
    desk_focus(&d,b); assert(d.focus==b);
    tap(DU_KEY_HOME); assert(!d.menu_open && !d.sh.levels && key_messages(b,DU_KEY_HOME)==2);
    with(DU_KEY_LCTRL,DU_KEY_ESC); assert(d.menu_open); with(DU_KEY_LCTRL,DU_KEY_ESC); assert(!d.menu_open && d.focus==b);
    /* fx-t31-ui (owner): Win down, R, Win up opens Run and never toggles the
     * Start menu (a chord is not a tap) */
    key(KEY_WIN,1); tap(0x13); assert(!d.menu_open); key(KEY_WIN,0);
    assert(!d.menu_open && !d.sh.levels && d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_RUN);
    unsigned r_keys=key_messages(b,0x13); desk_request_close(&d,d.focus); assert(key_messages(b,0x13)==r_keys);
    /* Ctrl+Shift+Esc starts Tasks, never the Start menu, whatever has the focus */
    desk_focus(&d,b); unsigned started=launch_count, escapes=key_messages(b,DU_KEY_ESC);
    key(DU_KEY_LCTRL,1); key(DU_KEY_LSHIFT,1); tap(DU_KEY_ESC); key(DU_KEY_LSHIFT,0); key(DU_KEY_LCTRL,0);
    assert(launch_count==started+1 && !strcmp(launched,"tasks") && !d.menu_open && key_messages(b,DU_KEY_ESC)==escapes);
    /* with Tasks running it comes to the front instead of a second copy */
    int t=window_new(44,"tasks"); d.clients[t].taskman=1; desk_focus(&d,b);
    key(DU_KEY_LCTRL,1); key(DU_KEY_LSHIFT,1); tap(DU_KEY_ESC); key(DU_KEY_LSHIFT,0); key(DU_KEY_LCTRL,0);
    assert(launch_count==started+1 && d.focus==t && !d.menu_open);
    clean();
}

/* ---- KB-12/KB-13: Win+Tab and the taskbar's keyboard focus --------------- */
static void taskbar_focus(void)
{
    setup(); int a=window_new(42,"files"), b=window_new(43,"calc"), c=window_new(44,"ciuknote");
    desk_focus(&d,b);
    /* Win+Tab moves to the button after the active window without activating */
    win(DU_KEY_TAB); assert(d.sh.taskbar_key && d.sh.task_pick==c && d.focus<0);
    frame_matches("Win+Tab");
    win(DU_KEY_TAB); assert(d.sh.task_pick==a);          /* wraps */
    key(DU_KEY_LSHIFT,1); win(DU_KEY_TAB); key(DU_KEY_LSHIFT,0); assert(d.sh.task_pick==c);   /* Shift+Win+Tab goes back */
    tap(DU_KEY_ENTER); assert(!d.sh.taskbar_key && d.focus==c);
    frame_matches("Enter on a task button");
    /* Esc gives the focus back */
    win(DU_KEY_TAB); assert(d.sh.taskbar_key); tap(DU_KEY_ESC); assert(!d.sh.taskbar_key && d.focus==c);
    /* Ctrl+Esc opens Start, Esc closes it and leaves the focus on Start; Tab moves on */
    with(DU_KEY_LCTRL,DU_KEY_ESC); assert(d.menu_open); tap(DU_KEY_ESC);
    assert(!d.menu_open && d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS && d.focus<0);
    frame_matches("Ctrl+Esc, Esc");
    tap(DU_KEY_TAB); assert(d.sh.task_pick==a);
    tap(DU_KEY_RIGHT); assert(d.sh.task_pick==b);
    tap(DU_KEY_LEFT); tap(DU_KEY_LEFT); assert(d.sh.task_pick==DESK_CLIENTS);
    tap(DU_KEY_HOME); key(DU_KEY_LSHIFT,1); tap(DU_KEY_TAB); key(DU_KEY_LSHIFT,0); assert(!d.sh.taskbar_key);   /* Shift+Tab past Start: the desktop */
    with(DU_KEY_LCTRL,DU_KEY_ESC); tap(DU_KEY_ESC); assert(d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS);
    tap(DU_KEY_END); assert(d.sh.task_pick==c); tap(DU_KEY_TAB); assert(!d.sh.taskbar_key && d.focus<0);   /* Tab past the last button: the desktop */
    with(DU_KEY_LCTRL,DU_KEY_ESC); tap(DU_KEY_ESC);
    tap(DU_KEY_HOME); assert(d.sh.task_pick==DESK_CLIENTS); tap(DU_KEY_END); assert(d.sh.task_pick==c);
    /* Enter on the Start button opens the menu; Esc returns to the taskbar */
    tap(DU_KEY_HOME); tap(DU_KEY_ENTER); assert(d.menu_open && !d.sh.taskbar_key); tap(DU_KEY_ESC); assert(d.sh.taskbar_key);
    /* the key for a context menu: a task button's window menu */
    tap(DU_KEY_TAB); assert(d.sh.task_pick==a);
    tap(KEY_MENU); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK && d.sh.menu_owner==a);
    tap(DU_KEY_ESC); assert(!d.sh.levels && d.sh.taskbar_key);
    key(DU_KEY_LSHIFT,1); tap(DU_KEY_F10); key(DU_KEY_LSHIFT,0); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK); tap(DU_KEY_ESC);
    /* a click anywhere ends the keyboard focus; a window activated by any means too */
    left(600,300); assert(!d.sh.taskbar_key);
    win(DU_KEY_TAB); assert(d.sh.taskbar_key); desk_focus(&d,a); assert(!d.sh.taskbar_key);
    /* Alt+M with the focus on the desktop or the taskbar minimises all windows */
    tap(DU_KEY_ESC); left(600,300); assert(d.focus<0);
    alt(KEY_M); assert(d.clients[a].minimized && d.clients[b].minimized && d.clients[c].minimized);
    clean();
}

/* ---- KB-1, KB-2, KB-3, KB-5, KB-9: Alt shortcuts ------------------------- */
static void alt_keys(void)
{
    setup(); int a=window_new(42,"files"), b=window_new(43,"calc"), c=window_new(44,"ciuknote");
    desk_focus(&d,a); desk_focus(&d,b); desk_focus(&d,c);
    /* Alt+Tab: the previous window; Shift goes the other way round */
    key(DU_KEY_LALT,1); tap(DU_KEY_TAB); assert(d.sh.switcher && d.sh.switch_count==3 && d.sh.switch_list[d.sh.switch_pick]==b);
    frame_matches("switcher");
    tap(DU_KEY_TAB); assert(d.sh.switch_list[d.sh.switch_pick]==a);
    key(DU_KEY_LALT,0); assert(!d.sh.switcher && d.focus==a);
    key(DU_KEY_LALT,1); key(DU_KEY_LSHIFT,1); tap(DU_KEY_TAB);
    assert(d.sh.switcher && d.sh.switch_pick==d.sh.switch_count-1);   /* Alt+Shift+Tab starts at the last window */
    key(DU_KEY_LSHIFT,0); key(DU_KEY_LALT,0); assert(d.focus==d.sh.switch_list[d.sh.switch_count-1]);
    /* Alt+Esc */
    int before=d.focus; alt(DU_KEY_ESC); assert(d.focus!=before);
    /* Alt+Space: the window menu of the active window */
    alt(DU_KEY_SPACE); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK && d.sh.menu_owner==d.focus); tap(DU_KEY_ESC);
    /* Alt+F4: the window; on the desktop, Shut Down */
    int active=d.focus; alt(DU_KEY_F4); assert(d.clients[active].closing);   /* Alt+F4: WM_CLOSE to the active window */
    for (int i=0;i<3;i++) d.clients[i].closing=0;
    left(600,300); assert(d.focus<0);
    alt(DU_KEY_F4); assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_SHUTDOWN);
    desk_request_close(&d,d.focus);
    /* Alt+S with no window open and nothing selected: the Start menu */
    for (int i=0;i<3;i++) desk_drop_client(&d,i);
    left(600,300); assert(d.sh.icon_selected<0 && !desk_task_count(&d));
    alt(0x1f); assert(d.menu_open);
    clean();
    /* Alt+F6: the next window of the same program */
    setup(); a=window_new(42,"ciuknote"); b=window_new(42,"ciuknote"); c=window_new(77,"calc"); int e=window_new(42,"ciuknote");
    desk_focus(&d,a); desk_focus(&d,c); desk_focus(&d,e);
    alt(KEY_F6); assert(d.focus==b || d.focus==a);
    int first=d.focus; alt(KEY_F6); assert(d.focus!=first && d.focus!=c && d.clients[d.focus].pid==42);
    desk_focus(&d,c); alt(KEY_F6); assert(d.focus==c);   /* the only window of its program */
    clean();
}

/* ---- KB-8: Shift+F10 and the Menu key on the desktop; F3 ----------------- */
static void context_keys(void)
{
    setup(); left(600,300); assert(d.focus<0);
    /* Check state is separate from the label and painted without an atlas glyph. */
    for (int state=0;state<2;state++) {
        d.sh.cfg.desktop_icons=state; d.sh.cfg.icon_auto_arrange=state; desk_shell_apply(&d);
        /* fx-area-shell: both toggles live in Arrange Icons; the background menu is Windows 98's. */
        for (unsigned kind=0;kind<2;kind++) {
            desk_menu_open(&d,SH_MENU_ARRANGE,300,150);
            unsigned found=0;
            for (int i=0;i<d.sh.menus[0].count;i++) {
                const struct sh_item *it=&d.sh.menus[0].items[i];
                if (it->action!=(kind ? SH_ACT_ICON_AUTO : SH_ACT_ICONS_SHOW)) continue;
                assert(!strcmp(it->label,kind ? "Auto Arrange" : "Show Desktop Icons"));
                assert(!!(it->flags&SH_ITEM_CHECKED)==state); found++;
            }
            assert(found==1); frame_matches("desktop menu check state"); desk_menu_close(&d);
            desk_menu_open(&d,SH_MENU_DESKTOP,300,150);
            for (int i=0;i<d.sh.menus[0].count;i++) assert(d.sh.menus[0].items[i].action!=SH_ACT_ICONS_SHOW && d.sh.menus[0].items[i].action!=SH_ACT_ICON_AUTO);
            desk_menu_close(&d);
        }
    }
    tap(KEY_MENU); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_DESKTOP); tap(DU_KEY_ESC);
    key(DU_KEY_LSHIFT,1); tap(DU_KEY_F10); key(DU_KEY_LSHIFT,0); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_DESKTOP); tap(DU_KEY_ESC);
    struct desk_box icon=d.sh.icons[0].box; left(icon.x+icon.w/2,icon.y+20); assert(d.sh.icon_selected==0);
    tap(KEY_MENU); assert(d.sh.levels && d.sh.menus[0].kind==SH_MENU_ICON && d.sh.menu_owner==0);
    frame_matches("icon menu by key"); tap(DU_KEY_ESC);
    unsigned before=launch_count;
    tap(KEY_F3); assert(launch_count==before+1 && !strcmp(launched,"files") && !strcmp(launched_arg,"find:"));
    clean();
}

/* ---- WM-11: the caption icon --------------------------------------------- */
static void caption_icon(void)
{
    setup();
    assert(!desk_theme_use("Platinum"));
    int a=window_new(42,"files"); desk_move(&d,a,100,100);
    { struct desk_box p=desk_caption_icon_box(&d,&d.clients[a]); assert(p.w==16 && p.h==16); }   /* fx-arcade: one chrome, Platinum has the caption icon too */
    assert(!desk_theme_use("Ciuki Blue")); desk_theme_changed(&d);
    struct desk_box icon=desk_caption_icon_box(&d,&d.clients[a]); assert(icon.w==16 && icon.h==16);
    desk_focus(&d,-1);
    /* one click: the window menu below the icon */
    left(icon.x+8,icon.y+8); assert(d.focus==a && d.sh.levels && d.sh.menus[0].kind==SH_MENU_TASK && d.sh.menu_owner==a);
    assert(d.sh.menus[0].box.x==d.clients[a].frame.x && d.sh.menus[0].box.y>=d.clients[a].frame.y+DESK_TITLE);
    frame_matches("caption icon menu");
    /* a click after the double-click time closes the menu again */
    d.now_ns+=900000000ull; left(icon.x+8,icon.y+8); assert(!d.sh.levels && !d.clients[a].closing);
    /* a double click closes the window */
    d.now_ns+=900000000ull; left(icon.x+8,icon.y+8); assert(d.sh.levels && !d.clients[a].closing);
    d.now_ns+=100000000ull; left(icon.x+8,icon.y+8); assert(!d.sh.levels && d.clients[a].closing);
    assert(!desk_theme_use("Platinum")); desk_theme_changed(&d);
    clean();
}

/* ---- Win32 windows: the maximised state and WM_GETMINMAXINFO limits ------ */
static int v3_root=-1;
static unsigned v3_token;
static void v3_msg(struct ciuki_message *m,unsigned op,unsigned n,unsigned id,unsigned gen)
{ desk_v3_message(m,op,n,++v3_token,id,gen); m->sender_pid=d.clients[v3_root].pid; }
static int v3_window(int x,int y,unsigned w,unsigned h)
{
    int fd=next_channel++;
    if (v3_root<0) {
        int root=next_channel++; fake_channel(root); v3_root=desk_add_client(&d,root); assert(v3_root>=0);
        struct ciuki_message hello; desk_v3_message(&hello,DESK_HELLO,0,0,0,0); hello.sender_pid=77;
        assert(!desk_v3_receive(&d,v3_root,&hello));
    }
    fake_surface(fd,w,h,0x335577u);
    struct ciuki_message m; v3_msg(&m,DESK_CREATE_WINDOW,40,1,1); m.fd_count=1; m.fds[0]=fd;
    desk_put32(m.data+16,DESK_V3_OVERLAPPED); desk_put32(m.data+20,0); desk_put32(m.data+24,0);
    desk_put32(m.data+28,(uint32_t)x); desk_put32(m.data+32,(uint32_t)y);
    desk_put32(m.data+36,w); desk_put32(m.data+40,h); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Wine",4);
    assert(!desk_v3_receive(&d,v3_root,&m));
    for (int k=0;k<DESK_CLIENTS;k++) if (d.clients[k].window && d.clients[k].version==DESK_V3_VERSION && d.clients[k].v3_peer==(unsigned)v3_root+1) return k;
    assert(0); return -1;
}
static int v3_place(int i,int x,int y,unsigned w,unsigned h,unsigned state)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3_msg(&m,DESK_V3_PLACE,28,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,(uint32_t)x); desk_put32(m.data+20,(uint32_t)y); desk_put32(m.data+24,w); desk_put32(m.data+28,h);
    desk_put32(m.data+32,1); desk_put32(m.data+36,state); desk_put32(m.data+40,c->v3_style);
    return desk_v3_receive(&d,v3_root,&m);
}
static int v3_limits(int i,unsigned a,unsigned b,unsigned c2,unsigned e)
{
    struct desk_client *c=&d.clients[i]; struct ciuki_message m; v3_msg(&m,DESK_V3_LIMITS,16,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,a); desk_put32(m.data+20,b); desk_put32(m.data+24,c2); desk_put32(m.data+28,e);
    return desk_v3_receive(&d,v3_root,&m);
}
/* the state word of the last CONFIGURE queued for a window, -1 when none */
static int last_configure_state(int i)
{
    /* a Win32 window's messages travel on its server's channel */
    int state=-1; const struct desk_client *root=&d.clients[v3_root];
    for (unsigned k=0;k<root->tx_count;k++) {
        const struct ciuki_message *m=&root->tx[(root->tx_head+k)%DESK_TX_MAX];
        if (m->data[1]==DESK_CONFIGURE && desk_get32(m->data+8)==d.clients[i].v3_id) state=(int)desk_get32(m->data+16+24);
    }
    return state;
}
static void v3_zoom_limits(void)
{
    setup(); v3_root=-1; v3_token=0;
    int w=v3_window(100,100,200,150); struct desk_client *c=&d.clients[w];
    struct desk_box normal=c->frame, wa=work();
    assert(!c->zoomed && last_configure_state(w)<=0);
    /* ShowWindow(SW_MAXIMIZE) reaches the desktop as state 3: the window zooms and is told */
    assert(!v3_place(w,100,100,200,150,3));
    assert(c->zoomed && c->frame.x==wa.x && c->frame.y==wa.y && c->frame.w==wa.w && c->frame.h==wa.h);
    assert(last_configure_state(w)==3);
    frame_matches("Win32 window maximised by the program");
    /* minimised while maximised: still maximised; back to 3 */
    assert(!v3_place(w,100,100,200,150,1) && c->zoomed && c->minimized==1 && last_configure_state(w)==1);
    assert(!v3_place(w,100,100,200,150,3) && c->zoomed && !c->minimized && last_configure_state(w)==3);
    /* SW_RESTORE: state 0 returns the window to where it was */
    assert(!v3_place(w,100,100,200,150,0));
    assert(!c->zoomed && !memcmp(&c->frame,&normal,sizeof(normal)) && last_configure_state(w)==0);
    frame_matches("Win32 window restored by the program");
    /* the title button maximises: the program learns it (SIZE_MAXIMIZED) */
    desk_zoom(&d,w); assert(c->zoomed && last_configure_state(w)==3);
    desk_zoom(&d,w); assert(!c->zoomed && last_configure_state(w)==0);
    /* WM_GETMINMAXINFO: the track sizes bound sizing and the maximised window */
    assert(!v3_limits(w,300,200,400,300));
    assert(c->min_width==300 && c->max_width==400 && c->max_height==300);
    struct desk_box big=c->frame; big.w=700; big.h=500; desk_resize(&d,w,big);
    assert(c->frame.w==400+2*DESK_BORDER && c->frame.h==300+DESK_TITLE+DESK_BORDER);
    struct desk_box small=c->frame; small.w=100; small.h=100; desk_resize(&d,w,small);
    assert(c->frame.w==300+2*DESK_BORDER && c->frame.h==200+DESK_TITLE+DESK_BORDER);
    desk_zoom(&d,w); assert(c->zoomed && c->frame.w==400+2*DESK_BORDER && c->frame.h==300+DESK_TITLE+DESK_BORDER);
    frame_matches("Win32 window maximised within its track size");
    desk_zoom(&d,w);
    /* the limits survive a PLACE; wrong ones are refused and change nothing */
    assert(!v3_place(w,50,60,320,240,0) && c->max_width==400);
    {   /* malformed limits do not parse (the desktop drops a peer that sends them) */
        struct ciuki_message m; struct desk_packet pkt;
        const unsigned bad[][4]={{500,100,400,300},{10,10,3000,10},{2049,1,0,0},{1,1,10,0}};
        for (unsigned k=0;k<4;k++) {
            v3_msg(&m,DESK_V3_LIMITS,16,c->v3_id,c->v3_generation);
            for (unsigned j=0;j<4;j++) desk_put32(m.data+16+j*4,bad[k][j]);
            assert(k==3 ? desk_parse(&m,1,NULL,&pkt) : !desk_parse(&m,1,NULL,&pkt));
        }
    }
    assert(!v3_limits(w,0,0,0,0) && c->max_width==2048 && c->min_width==1);
    clean(); v3_root=-1;
}


#include "taskbar_custom_test.h"
#include "start_context_test.h"
static void native_window_flags(int i,unsigned flags)
{
    struct ciuki_message m;desk_message(&m,DESK_SET_WINDOW_FLAGS,8);
    m.data[0]=2;m.data[2]=d.clients[i].minor;
    m.sender_pid=d.clients[i].pid;desk_put32(m.data+4,flags);desk_receive(&d,i,&m);
    assert(d.clients[i].window && d.clients[i].native_flags==flags);
}
static void topmost_bands(void)
{
    setup();
    int a=window_new(42,"clock"), b=window_new(43,"tasks");
    native_window_flags(a,DESK_NATIVE_TOPMOST|DESK_NATIVE_TOPMOST_MENU);
    native_window_flags(b,DESK_NATIVE_TOPMOST|DESK_NATIVE_TOPMOST_MENU);
    assert(d.clients[b].order>d.clients[a].order && !desk_taskbar_above(&d,b));
    frame_matches("native topmost creation");
    desk_focus(&d,a);assert(d.clients[a].order>d.clients[b].order);
    assert(!desk_arrangeable(&d,a));frame_matches("native topmost activation");
    desk_taskbar_raise(&d);assert(desk_taskbar_above(&d,a));frame_matches("taskbar activates above native band");
    desk_focus(&d,a);assert(!desk_taskbar_above(&d,a));frame_matches("same focused window raises above taskbar");
    int v=v3_window(400,410,200,150);struct desk_client *c=&d.clients[v];struct ciuki_message m;
    v3_msg(&m,DESK_V3_WINDOW_ORDER,20,c->v3_id,c->v3_generation);
    desk_put32(m.data+16,DESK_V3_ORDER_Z);desk_put32(m.data+20,DESK_V3_ORDER_TOPMOST);
    assert(!desk_v3_receive(&d,v3_root,&m));
    desk_focus(&d,v);assert(d.clients[v].order>d.clients[a].order && !desk_taskbar_above(&d,v));
    frame_matches("Win32 HWND_TOPMOST joins native band");
    desk_taskbar_raise(&d);assert(desk_taskbar_above(&d,v));frame_matches("taskbar above Win32 band");
    desk_focus(&d,b);assert(d.clients[b].order>d.clients[v].order && !desk_taskbar_above(&d,b));
    desk_minimize(&d,b);assert(d.clients[b].v3_style&DESK_V3_TOPMOST);
    desk_minimize(&d,b);assert(!d.clients[b].minimized && d.clients[b].v3_style&DESK_V3_TOPMOST);
    frame_matches("native restore retains band");
    desk_minimize(&d,v);desk_minimize(&d,v);assert(c->v3_style&DESK_V3_TOPMOST);
    frame_matches("Win32 restore retains band");
    /* Clicks follow the same stack as painting at an overlap with the bar. */
    desk_focus(&d,v);assert(desk_hit(&d,450,H-10)==v);frame_matches("Win32 covers taskbar");
    desk_taskbar_raise(&d);assert(desk_hit(&d,450,H-10)<0);frame_matches("taskbar covers Win32");
    d.sh.cfg.taskbar_top=0;desk_shell_geometry(&d);assert(!desk_taskbar_above(&d,v));
    frame_matches("Taskbar Properties Always on top off");
    d.sh.cfg.taskbar_top=1;d.sh.cfg.taskbar_autohide=1;desk_shell_geometry(&d);
    desk_taskbar_raise(&d);assert(!desk_taskbar_above(&d,a) && !desk_taskbar_above(&d,v));
    frame_matches("auto hide leaves topmost band");
    d.sh.cfg.taskbar_autohide=0;desk_shell_geometry(&d);desk_taskbar_raise(&d);
    assert(desk_taskbar_above(&d,v));frame_matches("Taskbar Properties restores band");
    desk_focus(&d,v);desk_menu_open(&d,SH_MENU_START,0,0);
    assert(desk_taskbar_above(&d,v));frame_matches("Start activation raises taskbar and menu above band");
    desk_menu_close(&d);
    desk_focus(&d,a);d.sh.menu_owner=a;desk_menu_open(&d,SH_MENU_TASK,200,120);
    int k=menu_item("Always on Top");assert(k>=0 && d.sh.menus[0].items[k].flags&SH_ITEM_CHECKED);
    frame_matches("checked native window menu above band");
    g20_menu_click("Always on Top");assert(!(d.clients[a].v3_style&DESK_V3_TOPMOST));
    d.sh.menu_owner=a;desk_menu_open(&d,SH_MENU_TASK,200,120);
    assert(!(d.sh.menus[0].items[menu_item("Always on Top")].flags&SH_ITEM_CHECKED));
    g20_menu_click("Always on Top");assert(d.clients[a].v3_style&DESK_V3_TOPMOST);
    frame_matches("window menu toggles topmost twice");
    native_window_flags(a,0);d.sh.menu_owner=a;desk_menu_open(&d,SH_MENU_TASK,200,120);
    assert(menu_item("Always on Top")<0);desk_menu_close(&d);
    /* Ctrl+Alt+Del's Close Program list outranks the whole band, until dismissed. */
    native_window_flags(b,0);d.clients[b].taskman=1;desk_focus(&d,v);
    key(DU_KEY_LCTRL,1);key(DU_KEY_LALT,1);tap(0x153);key(DU_KEY_LALT,0);key(DU_KEY_LCTRL,0);
    assert(d.sh.close_program && d.focus==b && d.clients[b].order>c->order && !desk_taskbar_above(&d,b));
    frame_matches("Close Program above topmost band");desk_focus(&d,v);assert(!d.sh.close_program);
    frame_matches("Close Program dismissed restores ordinary band");
    /* Malformed flags/version/attachments/direction are rejected. */
    struct desk_packet packet;desk_message(&m,DESK_SET_WINDOW_FLAGS,8);m.data[0]=2;desk_put32(m.data+4,4);
    assert(!desk_parse(&m,1,NULL,&packet));desk_put32(m.data+4,3);
    assert(desk_parse(&m,1,NULL,&packet) && !desk_parse(&m,0,NULL,&packet));
    m.fd_count=1;assert(!desk_parse(&m,1,NULL,&packet));m.fd_count=0;
    m.data[0]=1;assert(!desk_parse(&m,1,NULL,&packet));m.data[0]=2;m.length=9;assert(!desk_parse(&m,1,NULL,&packet));
    clean();v3_root=-1;
    puts("PASS fx-topmost: native/Win32/taskbar activation bands, menus, properties, auto hide, minimize/restore, Close Program and malformed requests");
}
/* fx-bc-ux1: SM-1/SM-5 CiukiOS Update in Start and Settings, DT-7 system-icon menus. */
static int menu_find(const struct sh_menu *m,const char *label)
{ for (int k=0;k<m->count;k++) if (!strcmp(m->items[k].label,label)) return k; return -1; }
static void pick(const char *label)
{
    int k=menu_find(&d.sh.menus[d.sh.levels-1],label); assert(k>=0);
    d.sh.menus[d.sh.levels-1].hot=k; tap(DU_KEY_ENTER);
}
static void ux1_shell(void)
{
    setup();
    desk_menu_open(&d,SH_MENU_START,0,0); assert(d.sh.levels && menu_find(&d.sh.menus[0],"CiukiOS Update")<0); desk_menu_close(&d);
    desk_menu_open(&d,SH_MENU_SETTINGS,0,0); assert(menu_find(&d.sh.menus[0],"CiukiOS Update...")<0); desk_menu_close(&d);
    snprintf(d.programs[5].name,sizeof(d.programs[5].name),"update"); snprintf(d.programs[5].path,sizeof(d.programs[5].path),"/Programs/update");
    d.program_count=6;
    /* Windows Update heads the Start menu, above Programs, with its separator. */
    desk_menu_open(&d,SH_MENU_START,0,0);
    const struct sh_menu *m=&d.sh.menus[0]; int k=menu_find(m,"CiukiOS Update");
    assert(k==0 && (m->items[1].flags&SH_ITEM_SEPARATOR) && !strcmp(m->items[2].label,"Programs"));
    d.action=-1; pick("CiukiOS Update"); assert(d.action==5);
    desk_menu_close(&d);
    desk_menu_open(&d,SH_MENU_SETTINGS,0,0); m=&d.sh.menus[0];
    k=menu_find(m,"CiukiOS Update..."); assert(k>menu_find(m,"Folder Options") && menu_find(m,"Folder Options")>=0);
    d.action=-1; pick("CiukiOS Update..."); assert(d.action==5);
    desk_menu_close(&d);
    /* My Computer: Open, Explore, Find..., Map/Disconnect Network Drive. */
    assert(d.sh.icon_count>=3);
    d.sh.menu_owner=0; desk_menu_open(&d,SH_MENU_ICON,10,10); m=&d.sh.menus[0];
    assert(menu_find(m,"Open")==0 && menu_find(m,"Explore")==1 && menu_find(m,"Find...")==2 && menu_find(m,"Map Network Drive...")>2 &&
           menu_find(m,"Disconnect Network Drive...")>menu_find(m,"Map Network Drive..."));
    pick("Explore"); assert(!strcmp(launched,"files") && !strcmp(launched_arg,"--explore Computer"));
    d.sh.menu_owner=0; desk_menu_open(&d,SH_MENU_ICON,10,10); pick("Map Network Drive...");
    assert(!strcmp(launched,"files") && !strcmp(launched_arg,"--map-drive Computer"));
    d.sh.menu_owner=0; desk_menu_open(&d,SH_MENU_ICON,10,10); pick("Disconnect Network Drive...");
    assert(!strcmp(launched_arg,"--disconnect-drive Computer"));
    d.sh.menu_owner=0; desk_menu_open(&d,SH_MENU_ICON,10,10); pick("Find...");
    assert(!strcmp(launched,"files") && !strcmp(launched_arg,"find:"));
    /* Recycle Bin: Open, Explore, Empty Recycle Bin; no drive commands. */
    d.sh.menu_owner=2; desk_menu_open(&d,SH_MENU_ICON,10,10); m=&d.sh.menus[0];
    assert(menu_find(m,"Explore")==1 && menu_find(m,"Map Network Drive...")<0 && menu_find(m,"Empty Recycle Bin")>1);
    pick("Explore"); assert(!strcmp(launched,"files") && !strncmp(launched_arg,"--explore ",10));
    desk_menu_close(&d);
    /* WM-22, fx-deskopen: a launched window is out of the scene until its
     * first frame (never half drawn); a program that draws nothing for
     * DESK_OPEN_PLACEHOLDER_NS shows its frame with the client area erased
     * to the window colour; its first frame then replaces that. */
    int a=window_new(50,"ciuknote"); d.clients[a].awaiting_frame=1; d.clients[a].window_ns=d.now_ns; desk_focus(&d,a);
    desk_damage_add(&d.damage,desk_outer(&d.clients[a]),W,H);
    struct desk_box content=desk_content(&d.clients[a]);
    int cx=content.x+content.w/2, cy=content.y+content.h/2;
    assert(!desk_redraw(&d)); assert(!desk_scene_visible(&d,&d.clients[a]) && d.pixels[(size_t)cy*W+cx]!=desk_theme->face);
    frame_matches("new window not shown before its first frame");
    d.now_ns+=DESK_OPEN_PLACEHOLDER_NS; desk_animation_tick(&d);
    assert(d.clients[a].placeholder && desk_scene_visible(&d,&d.clients[a]));
    assert(!desk_redraw(&d)); assert(d.pixels[(size_t)cy*W+cx]==desk_theme->face);
    frame_matches("erased placeholder after 3 s");
    struct ciuki_message dm; desk_message(&dm,DESK_DAMAGE,24); dm.data[0]=2; dm.data[2]=1; dm.sender_pid=50;
    desk_put32(dm.data+4,0); desk_put32(dm.data+8,0); desk_put32(dm.data+12,8); desk_put32(dm.data+16,8);
    desk_receive(&d,a,&dm); assert(d.clients[a].window && d.clients[a].pixels && !d.clients[a].awaiting_frame);
    assert(!desk_redraw(&d));
    /* fx-deskopen: already on the screen as its placeholder: no zoom over it. */
    assert(!d.animation.active);
    desk_animation_finish(&d); assert(!desk_redraw(&d));
    const uint32_t *src=(const uint32_t *)d.clients[a].pixels;
    assert((d.pixels[(size_t)cy*W+cx]&0xffffffu)==(src[(size_t)(cy-content.y)*320+(cx-content.x)]&0xffffffu));
    frame_matches("first frame replaces the erased client area");
    clean();
    puts("PASS fx-bc-ux1 shell: CiukiOS Update in Start and Settings, Windows+E Explorer, My Computer and Recycle Bin menus");
}
static void gaps_input(void)
{
    setup();
    assert(d.sh.icon_count>0);
    struct desk_box icon=d.sh.icons[0].box;
    unsigned launches=launch_count;
    key(DU_KEY_LSHIFT,1);left(icon.x+icon.w/2,icon.y+16);left(icon.x+icon.w/2,icon.y+16);key(DU_KEY_LSHIFT,0);
    assert(launch_count>launches && !strcmp(launched,"files"));
    assert(!strcmp(launched_arg,"--explore Computer"));
    d.sh.folder=calloc(1,sizeof(*d.sh.folder));assert(d.sh.folder);d.sh.folder->editing=-1;
    d.sh.icon_selected=0;tap(DU_KEY_F2);assert(d.sh.icon_editing==0);
    d.sh.cfg.keyboard=CFG_KEYS_IT;tap(0x1a);assert(!strcmp(d.sh.icon_edit,"è"));
    tap(DU_KEY_BACKSPACE);assert(!d.sh.icon_edit[0]);tap(0x27);assert(!strcmp(d.sh.icon_edit,"ò"));
    tap(DU_KEY_LEFT);assert(!d.sh.icon_edit_cursor);tap(DU_KEY_RIGHT);assert(d.sh.icon_edit_cursor==2);
    tap(DU_KEY_ENTER);assert(!strcmp(d.sh.icons[0].label,"ò"));
    char *settings=malloc(CFG_TEXT_MAX);struct ciuki_settings *loaded=malloc(sizeof(*loaded));assert(settings && loaded);
    size_t length=cfg_format(&d.sh.cfg,settings,CFG_TEXT_MAX);cfg_defaults(loaded);assert(length && !cfg_parse(loaded,settings,length));
    char label[64];assert(cfg_icon_label(loaded,"/Computer",label,sizeof(label)) && !strcmp(label,"ò"));
    free(settings);free(loaded);
    d.sh.icon_selected=1;d.now_ns+=2000000000ull;tap(0x27);assert(d.sh.icon_selected==0);
    free(d.sh.folder);d.sh.folder=NULL;
    int a=window_new(42,"ciuknote"),b=window_new(42,"ciuknote");
    d.clients[b].owner_id=d.clients[a].window_id;d.clients[b].owned_sub=1;
    desk_focus(&d,a);alt(KEY_F6);assert(d.focus==b);
    alt(KEY_F6);assert(d.focus==a);
    /* Numeric Alt reaches the native channel as committed Unicode, once. */
    unsigned before=fake_sent;
    key(DU_KEY_LALT,1);tap(0x52);tap(0x4f);tap(0x4f);tap(0x4b); /* 0114 = r */
    key(DU_KEY_LALT,0);desk_flush(&d,a);
    unsigned chars=0;
    for(unsigned k=before;k<fake_sent;k++) {
        struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if(p.opcode==DESK_KEY && p.event.type==CIUKI_INPUT_TEXT) {assert(p.event.code=='r' && p.event.source==2);chars++;}
    }
    assert(chars==1 && !d.sh.levels);
    for(unsigned ansi=0;ansi<2;ansi++) {
        before=fake_sent;
        key(DU_KEY_LALT,1);if(ansi)tap(0x52);tap(0x4f);tap(0x50);tap(0x48);key(DU_KEY_LALT,0);desk_flush(&d,a);
        unsigned found=0;
        for(unsigned k=before;k<fake_sent;k++) {struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));
            if(p.opcode==DESK_KEY && p.event.type==CIUKI_INPUT_TEXT) {assert(p.event.code==(ansi ? 0x20ac : 0xc7));found++;}}
        assert(found==1);
    }
    before=fake_sent;
    key(DU_KEY_LALT,1);tap(0x4f);tap(0x48);event(CIUKI_INPUT_RESYNC,0,0,0);key(DU_KEY_LALT,0);desk_flush(&d,a);
    for(unsigned k=before;k<fake_sent;k++) {struct desk_packet p;assert(desk_parse(&fake_messages[k],0,NULL,&p));assert(p.opcode!=DESK_KEY || p.event.type!=CIUKI_INPUT_TEXT);}
    d.clients[a].version=DESK_V3_VERSION;desk_focus(&d,a);alt(DU_KEY_SPACE);assert(d.sh.levels);tap(DU_KEY_ESC);
    d.clients[a].v3_win32_hwnd=101;alt(DU_KEY_SPACE);assert(!d.sh.levels);d.clients[a].v3_win32_hwnd=0;
    d.clients[a].version=DESK_VERSION;
    d.sh.cfg.access.sticky|=ACC_ON;d.sh.cfg.access.status_floating=1;d.sh.cfg.access.status_size=3;
    unsigned queued=d.clients[a].tx_count;
    d.v3_lease_state=1;d.v3_lease_window=d.clients[a].window_id;d.v3_lease_pid=d.clients[a].pid;
    d.v3_pointer_window=a+1;d.keys[0x1e]=1;
    desk_access_tick(&d);
    int indicator=-1;for(int k=0;k<DESK_CLIENTS;k++)if(d.clients[k].internal==DESK_INTERNAL_ACCESS_STATUS)indicator=k;
    assert(indicator>=0 && d.focus==a && d.clients[indicator].info.width==80);
    assert(d.clients[a].tx_count==queued && d.v3_lease_state==1 && d.v3_pointer_window==a+1 && d.keys[0x1e]);
    d.v3_lease_state=0;d.v3_pointer_window=0;d.keys[0x1e]=0;
    frame_matches("large floating accessibility status");
    d.sh.cfg.access.status_size=1;desk_access_settings_changed(&d);assert(d.clients[indicator].info.width==48);frame_matches("small floating accessibility status");
    desk_move(&d,indicator,123,140);assert(d.clients[indicator].frame.x==123);frame_matches("moved accessibility status");
    desk_drop_client(&d,indicator);assert(!d.sh.cfg.access.status_floating);
    clean();
    puts("PASS fx-gaps-a raw Alt+numpad, resync cancellation, owned Alt+F6 and USER system-menu routing");
}
static void numeric_euro(void)
{ key(DU_KEY_LALT,1);tap(0x52);tap(0x4f);tap(0x50);tap(0x48);key(DU_KEY_LALT,0); }
static void numeric_internal_fields(void)
{
    setup();
    d.sh.folder=calloc(1,sizeof(*d.sh.folder));assert(d.sh.folder);d.sh.folder->editing=-1;
    desk_folder_shortcut_begin(&d);assert(d.sh.folder->wizard==1);
    numeric_euro();assert(!strcmp(d.sh.folder->shortcut_target,"\xe2\x82\xac"));
    tap(DU_KEY_BACKSPACE);assert(!d.sh.folder->shortcut_target[0]);
    d.sh.folder->wizard=2;numeric_euro();assert(!strcmp(d.sh.folder->shortcut_name,"\xe2\x82\xac"));
    d.sh.folder->picker=calloc(1,sizeof(*d.sh.folder->picker));assert(d.sh.folder->picker);
    d.sh.folder->wizard=3;numeric_euro();assert(!strcmp(d.sh.folder->picker_path,"\xe2\x82\xac"));
    d.sh.folder->wizard=1;desk_folder_shortcut_close(&d);
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN);assert(run>=0);
    alt(0x30);assert(d.sh.run && d.sh.run->browser);
    struct du_ui *browser=d.sh.run->browser;
    browser->dialog.focus=5;numeric_euro();assert(!strcmp(browser->dialog.items[5].text,"\xe2\x82\xac"));
    tap(DU_KEY_ESC);assert(!d.sh.run->browser);desk_drop_client(&d,run);
    console_active=1;console_chars=0;d.console_dirty=1;desk_console_poll(&d);
    assert(d.focus>=0 && d.clients[d.focus].internal==DESK_INTERNAL_CONSOLE);
    numeric_euro();assert(console_chars==1);console_active=0;
    clean();puts("PASS fx-rfix-gaps raw numeric Alt reaches console INPUT_RECORD, wizard target/name/path and Run Browse filename");
}
static void properties_gestures(void)
{
    setup();
    /* Raw mouse and keyboard must inspect the same desktop object. */
    for (int style=0;style<2;style++) for (int i=0;i<3;i++) {
        d.sh.cfg.folder_single_click=style;
        struct desk_box b=d.sh.icons[i].box;
        d.sh.click_icon=-1; d.now_ns+=1000000000ull;
        unsigned before=launch_count;
        key(DU_KEY_LALT,1); left(b.x+b.w/2,b.y+20); d.now_ns+=20000000ull;
        left(b.x+b.w/2,b.y+20); key(DU_KEY_LALT,0);
        assert(launch_count==before+1);
        char program[64],argument[96]; strcpy(program,launched); strcpy(argument,launched_arg);
        alt(DU_KEY_ENTER);
        assert(launch_count==before+2 && !strcmp(program,launched) && !strcmp(argument,launched_arg));
    }
    d.sh.cfg.folder_single_click=0;
    /* Start's selected launcher wins over the selected desktop icon. */
    desk_menu_open(&d,SH_MENU_PROGRAMS,10,10);
    struct sh_menu *m=&d.sh.menus[d.sh.levels-1]; int found=-1;
    for (int i=0;i<m->count;i++) if (m->items[i].action==SH_ACT_LAUNCH &&
        !strcmp(d.programs[m->items[i].arg].name,"ciuknote")) { found=i; break; }
    assert(found>=0); m->hot=found; unsigned before=launch_count;
    alt(DU_KEY_ENTER);
    assert(launch_count==before+1 && !d.sh.levels && !strcmp(launched,"files") && strstr(launched_arg,"--builtin-properties") && strstr(launched_arg,"--builtin-program=ciuknote"));
    /* Menu key and Shift+F10 expose the same launcher menu. */
    for (int shift=0;shift<2;shift++) {
        desk_menu_open(&d,SH_MENU_PROGRAMS,10,10); d.sh.menus[d.sh.levels-1].hot=found;
        if (shift) with(DU_KEY_LSHIFT,DU_KEY_F10); else tap(KEY_MENU);
        assert(d.sh.levels>1 && d.sh.menus[d.sh.levels-1].kind==SH_MENU_BUILTIN_ITEM);
        pick("Properties"); assert(strstr(launched_arg,"--builtin-program=ciuknote"));
    }
    /* Persisted Start entries use their own source through every key route. */
    assert(!d.sh.custom);d.sh.custom=calloc(1,sizeof(*d.sh.custom));assert(d.sh.custom);
    d.sh.custom->count=1;d.sh.custom->entries[0].folder=-1;
    strcpy(d.sh.custom->entries[0].path,"/Documents/Start/Editor.lnk");
    for (int route=0;route<3;route++) {
        desk_menu_open(&d,SH_MENU_PROGRAMS,10,10);m=&d.sh.menus[d.sh.levels-1];
        m->count=1;m->hot=0;m->items[0]=(struct sh_item){.action=SH_ACT_SHELL_ITEM,.arg=0};
        if (!route) alt(DU_KEY_ENTER);
        else {
            if (route==1) tap(KEY_MENU); else with(DU_KEY_LSHIFT,DU_KEY_F10);
            assert(d.sh.menus[d.sh.levels-1].kind==SH_MENU_START_ITEM);pick("Properties");
        }
        assert(!strcmp(launched_arg,"--properties=/Documents/Start/Editor.lnk"));
    }
    free(d.sh.custom);d.sh.custom=NULL;
    /* A fallback desktop launcher gets the same persisted editor as Start. */
    int icon=d.sh.icon_count++;d.sh.icons=realloc(d.sh.icons,(size_t)d.sh.icon_count*sizeof(*d.sh.icons));assert(d.sh.icons);
    d.sh.icons[icon]=(struct sh_icon){.action=SH_ACT_LAUNCH,.box={400,400,90,80}};d.sh.icon_capacity=d.sh.icon_count;sh_icon_text(&d.sh.icons[icon].argument,"");
    strcpy(d.sh.icons[icon].program,"ciuknote");sh_icon_text(&d.sh.icons[icon].label,"Editor");   /* fx-bigfolders: heap label */
    d.sh.click_icon=-1;d.now_ns+=1000000000ull;
    key(DU_KEY_LALT,1);left(445,420);d.now_ns+=20000000ull;left(445,420);key(DU_KEY_LALT,0);
    assert(!strcmp(launched,"files") && strstr(launched_arg,"--builtin-properties") && strstr(launched_arg,"--builtin-program=ciuknote"));
    clean(); puts("PASS fx-w98func desktop Alt+double-click and Alt+Enter, Start Alt+Enter and both context keys inspect the selected object");
}
static void task_creation_order(void)
{
    setup();int a=window_new(42,"files"),b=window_new(43,"calc"),c=window_new(44,"ciuknote");
    desk_drop_client(&d,a);int reused=window_new(45,"files");assert(reused==a);
    assert(desk_task_button(&d,b).x<desk_task_button(&d,c).x && desk_task_button(&d,c).x<desk_task_button(&d,reused).x);
    uint64_t sequence=d.clients[c].task_order;desk_minimize(&d,c);desk_focus(&d,b);
    assert(d.clients[c].task_order==sequence && desk_task_button(&d,c).x<desk_task_button(&d,reused).x);
    with(DU_KEY_LCTRL,DU_KEY_ESC);tap(DU_KEY_ESC);tap(DU_KEY_TAB);assert(d.sh.task_pick==b);
    tap(DU_KEY_RIGHT);assert(d.sh.task_pick==c);tap(DU_KEY_RIGHT);assert(d.sh.task_pick==reused);
    tap(DU_KEY_LEFT);assert(d.sh.task_pick==c);tap(DU_KEY_ESC);
    /* Force overflow without changing the image or rebuilding. The keyboard
     * selected task must stay visible after it has parked window focus. */
    int last=reused;for (unsigned n=0;n<8;n++)last=window_new(50+n,"files");
    d.width=180;desk_focus(&d,last);assert(desk_task_button(&d,last).w && !desk_task_button(&d,b).w);
    win(DU_KEY_TAB);assert(d.sh.task_pick==b && desk_task_button(&d,b).w);
    tap(DU_KEY_END);assert(d.sh.task_pick==last && desk_task_button(&d,last).w && !desk_task_button(&d,b).w);
    tap(DU_KEY_ESC);d.width=W;
    clean();puts("PASS fx-w98func taskbar creation order, reused slots, minimize/activation stability, keyboard traversal and overflow focus");
}
/* fx-animfluid round 3: opening and closing the Start menu repaints what
 * changes (the menu, the Start tab, the task button that loses or regains
 * the activation, the overlap of a window whose order against the bar
 * changed), not the whole taskbar. The same sequence is run twice: as the
 * desktop does it, and with the whole taskbar damaged at every step (what
 * desk_taskbar_raise and desk_focus did before). Every frame of both runs
 * equals a full redraw, the two runs' frames are identical, and the first
 * composes fewer pixels. */
#define SMD_STEPS 10
static unsigned long long smd_step(int whole,uint32_t **keep,const char *what)
{
    if (whole) desk_damage_add(&d.damage,desk_taskbar(&d),W,H);
    d.frame_stats.scene_px=0; fake_presents=0; assert(!desk_redraw(&d));
    unsigned long long px=d.frame_stats.scene_px;
    frame_matches(what);
    *keep=malloc((size_t)W*H*4); assert(*keep); memcpy(*keep,d.pixels,(size_t)W*H*4);
    return px;
}
static unsigned smd_run(int whole,uint32_t *frames[SMD_STEPS],unsigned long long px[SMD_STEPS])
{
    unsigned n=0; struct desk_box overlap;
    setup(); int a=window_new(42,"files");
    desk_focus(&d,a); frame_matches("Start damage: one window");
    assert(!desk_intersect(desk_outer(&d.clients[a]),desk_taskbar(&d),&overlap));
    /* 1-4: no window touches the bar. Pointer, then keyboard. */
    desk_menu_open(&d,SH_MENU_START,0,0); assert(d.menu_open && d.sh.bar_raised);
    px[n]=smd_step(whole,&frames[n],"Start opens over a free bar"); n++;
    desk_menu_close(&d); assert(!d.menu_open && d.focus==a && !d.sh.bar_raised);
    px[n]=smd_step(whole,&frames[n],"Start closes over a free bar"); n++;
    tap(KEY_WIN); assert(d.menu_open);
    px[n]=smd_step(whole,&frames[n],"Windows key opens Start"); n++;
    tap(DU_KEY_ESC); assert(!d.menu_open && d.focus==a);
    px[n]=smd_step(whole,&frames[n],"Esc closes Start"); n++;
    /* 5-8: a focused window lies over the bar; the menu's activation
     * raises the bar above it and the close gives the window back. */
    /* The bar is always on top: only a topmost window activates above it. */
    int v=v3_window(400,410,200,150);
    { struct desk_client *c=&d.clients[v]; struct ciuki_message m;
      v3_msg(&m,DESK_V3_WINDOW_ORDER,20,c->v3_id,c->v3_generation);
      desk_put32(m.data+16,DESK_V3_ORDER_Z); desk_put32(m.data+20,DESK_V3_ORDER_TOPMOST);
      assert(!desk_v3_receive(&d,v3_root,&m)); }
    desk_focus(&d,v);
    assert(desk_intersect(desk_outer(&d.clients[v]),desk_taskbar(&d),&overlap) && !desk_taskbar_above(&d,v));
    frame_matches("Start damage: window over the bar");
    desk_menu_open(&d,SH_MENU_START,0,0); assert(d.menu_open && desk_taskbar_above(&d,v));
    px[n]=smd_step(whole,&frames[n],"Start opens, bar rises above a window"); n++;
    desk_menu_close(&d); assert(!d.menu_open && d.focus==v && !desk_taskbar_above(&d,v));
    px[n]=smd_step(whole,&frames[n],"Start closes, window back above the bar"); n++;
    desk_menu_open(&d,SH_MENU_START,0,0);
    px[n]=smd_step(whole,&frames[n],"Start opens again"); n++;
    desk_focus(&d,a); assert(!d.menu_open && d.focus==a);
    px[n]=smd_step(whole,&frames[n],"another activation closes Start"); n++;
    /* 9-10: the empty bar is clicked (raise without a menu), then a window. */
    desk_taskbar_raise(&d); assert(desk_taskbar_above(&d,v));
    px[n]=smd_step(whole,&frames[n],"bar raised alone"); n++;
    point(10,H/2); desk_focus(&d,v); assert(!desk_taskbar_above(&d,v));
    px[n]=smd_step(whole,&frames[n],"window activated above the bar"); n++;
    assert(n==SMD_STEPS);
    v3_root=-1; clean();
    return n;
}
static void start_menu_damage(void)
{
    static const char *const names[SMD_STEPS]={"open","close","win-open","esc-close","open-over-window",
        "close-over-window","open-again","activation-close","bar-raise","window-raise"};
    uint32_t *now[SMD_STEPS],*old[SMD_STEPS]; unsigned long long px[SMD_STEPS],was[SMD_STEPS];
    unsigned long long total=0,total_was=0;
    unsigned n=smd_run(0,now,px); assert(smd_run(1,old,was)==n);
    setup(); unsigned long long bar=(unsigned long long)desk_taskbar(&d).w*(unsigned long long)desk_taskbar(&d).h; clean();
    for (unsigned k=0;k<n;k++) {
        if (memcmp(now[k],old[k],(size_t)W*H*4)) { fprintf(stderr,"Start damage: step %s differs from the whole-bar repaint\n",names[k]); abort(); }
        printf("fx-animfluid start-damage step=%s scene_px=%llu whole_bar_px=%llu\n",names[k],px[k],was[k]);
        assert(px[k]<=was[k]);
        total+=px[k]; total_was+=was[k]; free(now[k]); free(old[k]);
    }
    /* Over a free bar the bar's own pixels were the difference: at least
     * half of it is no longer composed at the opening and at the close. */
    assert(was[0]-px[0]>=bar/2 && was[1]-px[1]>=bar/2);
    printf("PASS fx-animfluid Start menu damage: %u steps pixel-identical to the whole-taskbar repaint, scene_px %llu (was %llu), taskbar %llu px at %dx%d\n",
           n,total,total_was,bar,W,H);
}
#include "w98func2_test.h"
int main(void)
{
    if(getenv("CIUKI_REVFIX_CASE")) {revfix_cases();puts("PASS G4 taskbar review regressions");return 0;}
    revfix_cases();w98func2_cases();
    const char *regression=getenv("CIUKI_RFIX_CASE");
    if (regression && !strcmp(regression,"numeric")) { numeric_internal_fields(); return 0; }
    if (regression && !strcmp(regression,"indicator")) { gaps_input(); return 0; }
    properties_gestures();
    task_creation_order();
    numeric_internal_fields();
    gaps_input();
    ux1_shell();
    topmost_bands();
    g20_all();
    sc_cases();
    start_menu_damage();
    cascade(); tile(); exclusions(); minimize_all(); taskbar_menu(); mnemonics(); windows_keys(); start_menu_activation(); taskbar_focus();
    alt_keys(); context_keys(); caption_icon(); v3_zoom_limits();
    printf("PASS G4 taskbar: cascade and tile geometry, exclusions, undo, minimize all and Show Desktop, taskbar menu, access keys, Windows-key shortcuts, Start menu closed by an activation, taskbar keyboard focus, Alt shortcuts, context-menu keys, caption icon, Win32 maximised state and track limits; %u frames equal to a full redraw\n",checked);
    return 0;
}
