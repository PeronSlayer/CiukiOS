/* Production window interaction replay and review frames. SPDX-License-Identifier: MIT */
#include "fake.h"
#include <deskui.h>
#include <textarea.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef DESK_CONSOLE_WINDOWS
#include "../../../apps/w32srv/console_protocol.h"
void desk_console_poll(struct desktop *);
static int console_live;
static INPUT_RECORD console_keys[64];
static unsigned console_key_count;
uint32_t desk_w32_exchange(const void *input,uint32_t bytes,void *output,uint32_t cap,uint32_t *used)
{
    (void)bytes;const struct w32r_request *a=input;assert(a->op==W32C_OP);
    struct w32r_reply r={.version=1};
    if(a->index==W32C_ENUM){if(!a->key&&console_live)r.key=1;else r.error=259;}
    else if(a->index==W32C_SNAPSHOT){
        struct w32c_state state={.id=1,.revision=1,.font=16,.processes=1,
            .info={.dwSize={80,300},.wAttributes=7,.srWindow={0,0,79,24}}};
        strcpy(state.title,"C:\\Tools\\console.exe");
        r.data_bytes=sizeof(state)+80*25*sizeof(CHAR_INFO);assert(cap>=sizeof(r)+r.data_bytes);
        memcpy((char *)output+sizeof(r),&state,sizeof(state));memset((char *)output+sizeof(r)+sizeof(state),0,80*25*sizeof(CHAR_INFO));
    }else if(a->index==W32C_INJECT){
        unsigned n=a->data_bytes/sizeof(INPUT_RECORD);assert(console_key_count+n<=64);
        memcpy(console_keys+console_key_count,(const char *)input+sizeof(*a)+a->path_bytes+a->name_bytes,a->data_bytes);console_key_count+=n;
    }else if(a->index==W32C_CLOSE)console_live=0;
    else assert(0);
    memcpy(output,&r,sizeof(r));*used=sizeof(r)+r.data_bytes;return 0;
}
#endif
static struct desktop d;
static const char *frames;
static void event(unsigned type,int code,int value,int value2)
{
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
}
static void point(int x,int y)
{
    /* Geometry destinations are pixels, not accelerated mouse counts. */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,
                               .value=x-d.mouse_x,.value2=y-d.mouse_y,.monotonic_ns=d.now_ns};
    desk_input(&d,&e);
}
static void tap(int key) { event(CIUKI_INPUT_KEY,key,1,0); event(CIUKI_INPUT_KEY,key,0,0); }
static void click(void) { event(CIUKI_INPUT_BUTTON,1,1,0); event(CIUKI_INPUT_BUTTON,1,0,0); }
static void chord(int key) { event(CIUKI_INPUT_KEY,DU_KEY_LALT,1,0); tap(key); event(CIUKI_INPUT_KEY,DU_KEY_LALT,0,0); }
static void save(const char *name)
{
    if (!frames) return;
    char path[1024]; snprintf(path,sizeof(path),"%s/%s.ppm",frames,name);
    FILE *f=fopen(path,"wb"); assert(f); fprintf(f,"P6\n800 600\n255\n");
    desk_composite(&d,(struct desk_box){0,0,800,600});
    for (unsigned k=0;k<800*600;k++) {
        uint32_t p=d.pixels[k]; unsigned char rgb[3]={p>>16,p>>8,p}; assert(fwrite(rgb,1,3,f)==3);
    }
    assert(!fclose(f));
    /* Capture painting is separate from the runtime save-under buffer. */
    d.frame_valid=0; d.cursor_valid=0; d.scanout_valid=0;
    desk_damage_add(&d.damage,(struct desk_box){0,0,800,600},800,600);
}
static void frame_matches(void)
{
    fake_presents=0; assert(!desk_redraw(&d));
    uint32_t *saved=malloc(800*600*4); assert(saved); memcpy(saved,d.pixels,800*600*4);
    desk_composite(&d,(struct desk_box){0,0,800,600});
    assert(!memcmp(saved,d.pixels,800*600*4)); free(saved);
}
static void motion_prepare(void);
static void motion_sample(const char *name)
{
    /* fx-u13integ2 / fx-u13anim: preparation precedes playback. Drive
     * actual compositor turns, retaining the one-position-per-tick check. */
    assert(d.animation.active);
    motion_prepare();
    assert(d.now_ns<=d.animation.started+75000000);
    d.now_ns=d.animation.started+75000000;desk_heartbeat(&d,d.now_ns);
    assert(d.animation.active && d.animation.step>=1);
    save(name);
}
static void clean(void)
{
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_render_release(&d); free(d.pixels); assert(!fake_live());
}
static void setup(void)
{
    fake_reset(); desk_init(&d,&fake_ops,800,600); desk_shell_enable(&d);
    d.pixels=calloc(800*600,4); assert(d.pixels); d.output=0;
    d.now_ns=1000000000ull;
}
static int window_new(int channel,int surface,unsigned pid)
{
    fake_channel(channel); int i=desk_add_client(&d,channel); assert(i>=0);
    struct ciuki_message m; desk_message(&m,DESK_HELLO,4); m.sender_pid=pid; m.data[0]=2; m.data[2]=1;
    desk_receive(&d,i,&m); fake_surface(surface,320,240,0x426a83);
    desk_message(&m,DESK_CREATE_WINDOW,48); m.data[0]=2; m.data[2]=1; m.sender_pid=pid;
    m.fd_count=1; m.fds[0]=surface;
    desk_put32(m.data+4,320); desk_put32(m.data+8,240); desk_put32(m.data+12,4); memcpy(m.data+16,"Test",4);
    const unsigned values[]={DESK_RESIZABLE,160,120,768,544,8,8};
    for (unsigned k=0;k<7;k++) desk_put32(m.data+20+k*4,values[k]);
    desk_receive(&d,i,&m); assert(d.clients[i].window);
    uint32_t *p=(uint32_t *)d.clients[i].pixels;
    for (unsigned y=0;y<240;y++) for (unsigned x=0;x<320;x++) p[y*320+x]=0x284052u+((x/8+y/8)%2)*0x527282u;
    return i;
}
/* u13anim starts playback after compositor preparation, as the real loop
 * presents it. Drive those phases before taking a timed motion snapshot. */
static void motion_prepare(void)
{
    for (unsigned n=0; d.animation.active && d.animation.hold.preparing; n++) {
        assert(n<128);
        assert(!desk_redraw(&d));
        /* A clockless host redraw makes preparation ready at now_ns. The
         * first tick adopts that origin; it must not consume playback. */
        if (d.animation.hold.preparing!=3) d.now_ns+=DESK_FRAME_NS;
        desk_heartbeat(&d,d.now_ns);
    }
}
static void motion_settle(void)
{
    for (unsigned n=0; d.animation.active || d.animation.hold.active; n++) {
        assert(n<128);
        d.now_ns+=DESK_FRAME_NS;
        desk_heartbeat(&d,d.now_ns);
        assert(!desk_redraw(&d));
    }
}
static void geometry(void)
{
    setup(); int i=window_new(10,11,42); struct desk_client *c=&d.clients[i];
    desk_move(&d,i,220,160); struct desk_box start=c->frame;
    const unsigned edges[]={1,2,4,8,5,6,9,10};
    const char *names[]={"resize-left","resize-right","resize-top","resize-bottom","resize-nw","resize-ne","resize-sw","resize-se"};
    for (unsigned n=0;n<8;n++) {
        c->frame=start;
        int x=edges[n]&1 ? start.x : edges[n]&2 ? start.x+start.w-1 : start.x+start.w/2;
        int y=edges[n]&4 ? start.y : edges[n]&8 ? start.y+start.h-1 : start.y+start.h/2;
        point(x,y);
#ifdef DESK_CURSOR_API
        const unsigned shapes[]={DESK_CURSOR_RESIZE_EW,DESK_CURSOR_RESIZE_EW,DESK_CURSOR_RESIZE_NS,DESK_CURSOR_RESIZE_NS,
            DESK_CURSOR_RESIZE_NWSE,DESK_CURSOR_RESIZE_NESW,DESK_CURSOR_RESIZE_NESW,DESK_CURSOR_RESIZE_NWSE};
        assert(d.cursor_shape==shapes[n]);
#endif
        save(names[n]); event(CIUKI_INPUT_BUTTON,1,1,0);
        assert(d.drag==i && d.resize_edges==edges[n]);
        point(x+(edges[n]&1 ? -24 : edges[n]&2 ? 24 : 0),y+(edges[n]&4 ? -24 : edges[n]&8 ? 24 : 0));
        save("resize-live"); event(CIUKI_INPUT_BUTTON,1,0,0);
#ifdef DESK_CURSOR_API
        assert(c->frame.w==start.w+((edges[n]&3)?24:0));
        assert(c->frame.h==start.h+((edges[n]&12)?24:0));
        if (edges[n]&1) assert(c->frame.x+c->frame.w==start.x+start.w);
        if (edges[n]&4) assert(c->frame.y+c->frame.h==start.y+start.h);
#endif
    }
    c->frame=start;
    point(start.x,start.y); event(CIUKI_INPUT_BUTTON,1,1,0); point(799,567);
#ifdef DESK_CURSOR_API
    assert(c->frame.w==166 && c->frame.h==147);
    assert(c->frame.x+c->frame.w==start.x+start.w && c->frame.y+c->frame.h==start.y+start.h);
#endif
    event(CIUKI_INPUT_BUTTON,1,0,0); c->frame=start;
    point(start.x+start.w-1,start.y+start.h-1); event(CIUKI_INPUT_BUTTON,1,1,0); point(799,567);
#ifdef DESK_CURSOR_API
    assert(c->frame.x+c->frame.w<=800 && c->frame.y+c->frame.h<=568);
    assert((c->frame.w-6-160)%8==0 && (c->frame.h-27-120)%8==0);
#endif
    event(CIUKI_INPUT_BUTTON,1,0,0); c->frame=start;
    point(start.x+90,start.y+12); click(); d.now_ns+=100000000; click(); save("double-title");
#ifdef DESK_CURSOR_API
    assert(c->zoomed && !c->collapsed && !desk_resize_hit(c,c->frame.x,c->frame.y));
    point(c->frame.x+90,c->frame.y+12);
    d.now_ns+=600000000; click(); d.now_ns+=100000000; click();
    assert(!c->zoomed && !memcmp(&start,&c->frame,sizeof(start)));
#else
    if (c->collapsed) desk_collapse(&d,i);
#endif
    chord(DU_KEY_SPACE); save("system-menu");
#ifdef DESK_CURSOR_API
    assert(d.sh.levels && d.sh.menu_owner==i);
    int row=-1; for (int k=0;k<d.sh.menus[0].count;k++) if (d.sh.menus[0].items[k].action==SH_ACT_TASK_SIZE) row=k;
    assert(row>=0); d.sh.menus[0].hot=row; tap(DU_KEY_ENTER);
    assert(d.keyboard_geometry==2 && d.drag==i);
    event(CIUKI_INPUT_BUTTON,1,0,0); assert(d.keyboard_geometry==2);
    tap(DU_KEY_RIGHT); tap(DU_KEY_DOWN); assert(c->frame.w==start.w+8 && c->frame.h==start.h);
    save("keyboard-size"); tap(DU_KEY_ESC); assert(!memcmp(&start,&c->frame,sizeof(start)));
    desk_geometry_begin(&d,i,0); tap(DU_KEY_LEFT); tap(DU_KEY_UP); tap(DU_KEY_ENTER);
    assert(c->frame.x==start.x-8 && c->frame.y==start.y-8 && d.drag==-1);
    desk_geometry_begin(&d,i,1); tap(DU_KEY_RIGHT); event(CIUKI_INPUT_RESYNC,0,0,0); assert(d.drag==-1 && !d.keyboard_geometry);
    struct desk_box stepped=c->frame;
    c->step_width=32; c->step_height=24;
    desk_geometry_begin(&d,i,1); tap(DU_KEY_RIGHT); tap(DU_KEY_DOWN);
    assert(c->frame.w==stepped.w+32 && c->frame.h==stepped.h);
    event(CIUKI_INPUT_KEY,DU_KEY_LALT,1,0); event(CIUKI_INPUT_KEY,DU_KEY_LALT,0,0);
    assert(!(d.sh.modifiers&DU_ALT)); tap(DU_KEY_ESC);
    assert(!memcmp(&stepped,&c->frame,sizeof(stepped)));
    desk_geometry_begin(&d,i,1); tap(DU_KEY_DOWN);
    assert(c->frame.h==stepped.h+24 && c->frame.w==stepped.w);tap(DU_KEY_ESC);
    desk_geometry_begin(&d,i,1); tap(DU_KEY_LEFT);
    assert(c->frame.x==stepped.x-32 && c->frame.w==stepped.w+32);tap(DU_KEY_ESC);
    desk_geometry_begin(&d,i,1); tap(DU_KEY_UP);
    assert(c->frame.y==stepped.y-24 && c->frame.h==stepped.h+24);tap(DU_KEY_ESC);
    c->step_width=c->step_height=8;
    point(c->frame.x+c->frame.w-1,c->frame.y+c->frame.h-1); event(CIUKI_INPUT_BUTTON,1,1,0);
    point(d.mouse_x+24,d.mouse_y+24); tap(DU_KEY_ESC); event(CIUKI_INPUT_BUTTON,1,0,0);
    assert(!memcmp(&stepped,&c->frame,sizeof(stepped)));
#else
    save("keyboard-size");
#endif
    desk_menu_close(&d); c->frame=start;
    frame_matches();
    /* fx-deskopen: each change starts from a presented frame, as on the
     * running desktop (save() leaves the frame to be repainted whole, and a
     * hold needs the screen it keeps). Maximise and restore show the window
     * at its new state only when the bands arrive: the outline frames show the
     * old screen under the bands. */
    desk_zoom(&d,i); motion_sample("maximize-outline");
    d.now_ns+=200000000; desk_heartbeat(&d,d.now_ns); motion_settle(); frame_matches(); desk_zoom(&d,i);
    frame_matches(); desk_minimize(&d,i); motion_sample("minimize-outline");
    d.now_ns+=200000000; desk_heartbeat(&d,d.now_ns); motion_settle(); frame_matches(); desk_minimize(&d,i);
    motion_sample("restore-outline");
#ifdef DESK_CURSOR_API
    assert(d.animation.active && d.animation.step>=1);   /* fx-deskmotion: one position per tick */
    frame_matches();
    /* fx-animfluid round 2: a whole repaint (this capture leaves the frame to be
     * repainted whole) puts the restored window on the screen at once; its image
     * does not go on growing over it (compositor.c motion_end_now). */
    assert(!d.animation.active && !d.animation.hold.active && !d.animation.sprite.img);
    d.now_ns+=200000000; desk_heartbeat(&d,d.now_ns); assert(!d.animation.active); frame_matches();
#endif
    desk_move(&d,i,-500,-500); assert(c->frame.y>=DESK_TOPBAR); desk_move(&d,i,5000,5000);
    assert(c->frame.y<=568-DESK_TITLE); save("drag-reachable"); clean();
}
static void windows(void)
{
    setup(); int a=window_new(10,11,42); int b=window_new(12,13,42); int c=window_new(14,15,43);
    desk_focus(&d,a); desk_focus(&d,c); desk_focus(&d,a); desk_drop_client(&d,a); save("close-focus");
#ifdef DESK_CURSOR_API
    assert(d.focus==b);
#endif
    a=window_new(16,17,44);
#ifdef DESK_CURSOR_API
    assert(d.clients[a].frame.x!=20);
#endif
    save("cascade"); point(d.clients[b].frame.x+40,d.clients[b].frame.y+50);
    /* The active top window cannot receive another window's content click. */
    desk_move(&d,a,440,250); desk_move(&d,c,440,64);
    point(d.clients[b].frame.x+40,d.clients[b].frame.y+50); event(CIUKI_INPUT_BUTTON,2,1,0); event(CIUKI_INPUT_BUTTON,2,0,0);
#ifdef DESK_CURSOR_API
    assert(d.focus==b);
#endif
    save("secondary-activation");
    event(CIUKI_INPUT_KEY,DU_KEY_LALT,1,0); tap(DU_KEY_TAB); assert(d.sh.switcher); save("alt-tab");
    event(CIUKI_INPUT_KEY,DU_KEY_LALT,0,0); assert(!d.sh.switcher);
    chord(DU_KEY_ESC); save("alt-esc");
    desk_focus(&d,b); struct desk_box owner=d.clients[b].frame;
    desk_shell_message(&d,"Question","The owner waits for this dialog.",0); int modal=d.focus; save("modal-owner");
#ifdef DESK_CURSOR_API
    assert(d.clients[modal].owner_id==d.clients[b].window_id);
    struct desk_box box=d.clients[modal].frame;
    int x=owner.x+(owner.w-box.w)/2, y=owner.y+(owner.h-box.h)/2;
    if (y<DESK_TOPBAR) y=DESK_TOPBAR;
    assert(box.x==x && box.y==y);
    desk_focus(&d,b); assert(d.focus==modal);
    chord(DU_KEY_ESC); assert(d.focus!=modal && d.clients[modal].order>d.clients[b].order);
    desk_focus(&d,b); assert(d.focus==modal);
    /* fx-owned-dialogs (Windows 98 taskbar): an inactive task with a modal
     * dialog is brought forward; the active one minimises with its dialog
     * and is restored with it. */
    desk_focus(&d,-1); desk_minimize(&d,b); assert(!d.clients[b].minimized && d.focus==modal);
    desk_minimize(&d,b); assert(d.clients[b].minimized && d.clients[modal].minimized && d.clients[modal].owner_hidden);
    desk_minimize(&d,b); assert(!d.clients[b].minimized && !d.clients[modal].minimized && d.focus==modal);
    desk_request_close(&d,modal); assert(d.focus==b);
#else
    (void)owner; (void)modal;
#endif
    clean();
}
static void cursors(void)
{
    setup(); int i=window_new(10,11,42); desk_move(&d,i,200,160);
    const char *names[]={"arrow","busy","arrow-busy","text","forbidden","resize-ew","resize-ns","resize-nwse","resize-nesw","move","hand","crosshair","precision"};
    for (unsigned n=0;n<13;n++) {
        point(340,270);
#ifdef DESK_CURSOR_API
        struct ciuki_message m; desk_message(&m,DESK_SET_CURSOR,8); m.data[0]=2; m.data[2]=1; m.sender_pid=42;
        desk_put32(m.data+4,n); desk_receive(&d,i,&m); assert(d.cursor_shape==n);
        struct desk_packet p; assert(desk_parse(&m,1,NULL,&p)); assert(!desk_parse(&m,0,NULL,&p));
        desk_put32(m.data+4,DESK_CURSOR_COUNT); assert(!desk_parse(&m,1,NULL,&p));
#endif
        char name[64]; snprintf(name,sizeof(name),"cursor-%s",names[n]); save(name);
    }
    int run=desk_internal_open(&d,DESK_INTERNAL_RUN);
    struct desk_box field=desk_content(&d.clients[run]);
    point(field.x+60,field.y+60); save("cursor-run-field");
#ifdef DESK_CURSOR_API
    assert(d.cursor_shape==DESK_CURSOR_TEXT);
    point(field.x+60,field.y+35); assert(d.cursor_shape==DESK_CURSOR_ARROW);
#endif
#ifdef DESK_CURSOR_API
    struct du_ui u; uint32_t *pixels=calloc(400*300,4); assert(pixels); du_init(&u,pixels,400,300);
    du_add(&u,DU_EDIT,1,(struct du_rect){10,30,150,24},"Ciuki"); u.mouse_x=20; u.mouse_y=40;
    assert(du_cursor_at(&u)==DESK_CURSOR_TEXT);
    du_add(&u,DU_SPLITTER,2,(struct du_rect){180,30,5,220},"")->vertical=1; u.mouse_x=182;
    assert(du_cursor_at(&u)==DESK_CURSOR_RESIZE_EW);
    struct du_widget *canvas=du_add(&u,DU_CANVAS,3,(struct du_rect){200,30,180,220},""); canvas->pointer_cursor=DESK_CURSOR_HAND;
    u.mouse_x=240; assert(du_cursor_at(&u)==DESK_CURSOR_HAND);
    canvas->disabled=1; assert(du_cursor_at(&u)==DESK_CURSOR_ARROW);   /* fx-shotfix1: no slashed circle over a disabled control */
    du_message(&u,1,"Modal","Owner blocked",0,NULL,0,0,0); u.mouse_x=1; u.mouse_y=1;
    assert(du_cursor_at(&u)==DESK_CURSOR_ARROW);   /* nor outside the modal dialog */
    u.mouse_x=u.dialog.box.x+4; u.mouse_y=u.dialog.box.y+4; assert(du_cursor_at(&u)==DESK_CURSOR_ARROW);
    struct du_rect old=u.dialog.box; du_resize(&u,pixels,380,280);
    assert(u.dialog.box.x==(380-old.w)/2 && u.dialog.box.y==(280-old.h)/2);
    du_dialog_close(&u); free(pixels);
#endif
    clean();
}
static void application_focus(void)
{
#ifdef DESK_CURSOR_API
    setup(); int a=window_new(10,11,42), b=window_new(12,13,43), c=window_new(14,15,44);
    strcpy(d.clients[a].application,"ciuknote"); strcpy(d.clients[b].application,"ciuknote");
    strcpy(d.clients[c].application,"files");
    desk_focus(&d,a); desk_drop_client(&d,a); assert(d.focus==b);
    desk_focus(&d,b); desk_minimize(&d,b); assert(d.focus==c);
    desk_minimize(&d,b); assert(d.focus==b); clean();
#endif
}
#ifdef DESK_CONSOLE_WINDOWS
static void console_shortcuts(void)
{
    setup();console_live=1;console_key_count=0;d.console_dirty=1;desk_console_poll(&d);
    int i=d.focus;assert(i>=0&&d.clients[i].internal==DESK_INTERNAL_CONSOLE);
    chord(DU_KEY_ENTER);
    assert(console_key_count==2&&console_keys[0].Event.KeyEvent.wVirtualKeyCode==18&&
        console_keys[1].Event.KeyEvent.wVirtualKeyCode==18&&!console_keys[1].Event.KeyEvent.bKeyDown);
    assert(d.clients[i].window&&d.clients[i].internal==DESK_INTERNAL_CONSOLE);
    event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);tap(0x2e);event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    assert(console_key_count==6&&console_keys[3].Event.KeyEvent.uChar.UnicodeChar==3&&
        console_keys[3].Event.KeyEvent.wVirtualKeyCode=='C'&&(console_keys[3].Event.KeyEvent.dwControlKeyState&8));
    tap(DU_KEY_F1);assert(console_keys[6].Event.KeyEvent.wVirtualKeyCode==0x70);
    int normal=window_new(10,11,42);
    desk_focus(&d,i);desk_focus(&d,normal);
    d.clients[normal].version=DESK_V3_VERSION;desk_v3_restack(&d);d.clients[normal].version=DESK_SHELL_VERSION;
    assert(d.clients[normal].order>d.clients[i].order&&desk_arrangeable(&d,i)&&desk_minimizable(&d,i));
    desk_minimize(&d,i);assert(d.clients[i].minimized);desk_minimize(&d,i);assert(!d.clients[i].minimized);
    clean();assert(!console_live);puts("PASS console shell Alt+Enter, raw modifier/function-key routing and ordinary stacking/minimization");
}
#endif
static void tab_navigation(void)
{
    setup(); int a=window_new(10,11,42), b=window_new(12,13,43);
    desk_focus(&d,-1); d.shell_test=d.tasks_test=d.app_test=0;
    tap(DU_KEY_TAB); assert(d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS);
    tap(DU_KEY_TAB); assert(d.sh.taskbar_key && d.sh.task_pick==a);
    tap(DU_KEY_TAB); assert(d.sh.taskbar_key && d.sh.task_pick==b);
    tap(DU_KEY_TAB); assert(!d.sh.taskbar_key && d.focus<0);
    event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,1,0);
    tap(DU_KEY_TAB); assert(d.sh.taskbar_key && d.sh.task_pick==b);
    tap(DU_KEY_TAB); assert(d.sh.task_pick==a);
    tap(DU_KEY_TAB); assert(d.sh.task_pick==DESK_CLIENTS);
    tap(DU_KEY_TAB); assert(!d.sh.taskbar_key && d.focus<0);
    event(CIUKI_INPUT_KEY,DU_KEY_LSHIFT,0,0);
    /* Application keys still belong to the application. */
    desk_focus(&d,a); tap(DU_KEY_TAB); assert(d.focus==a && !d.sh.taskbar_key);
    clean();
}
/* fx-deskmotion2 (lead decisions 2026-11-20): the shell's own windows zoom
 * open and closed (only the "Shutting down" status window appears at once),
 * and the hover tooltip fades in over SH_TIP_FADE_NS, one step a refresh,
 * blended over the screen below it (Windows 2000 SPI_SETTOOLTIPFADE), with
 * the menus' switch, never in Safe Mode. */
static void motion2(void)
{
    setup();
    assert(!desk_redraw(&d));   /* fx-deskopen: an open zooms from a presented frame (the hold keeps it) */
    int about=desk_internal_open(&d,DESK_INTERNAL_ABOUT); assert(about>=0);
    assert(d.animation.active && d.animation.kind==DESK_ANIM_OPEN && d.clients[about].animated && d.animation.hold.active);
    desk_animation_finish(&d); assert(!d.animation.active);
    desk_drop_client(&d,about);
    assert(d.animation.active && d.animation.kind==DESK_ANIM_CLOSE);
    desk_animation_finish(&d);
    int power=desk_internal_open(&d,DESK_INTERNAL_POWER);
    assert(power<0 || !d.animation.active);
    if (power>=0) desk_drop_client(&d,power);
    desk_animation_finish(&d); assert(!desk_redraw(&d));
    /* The tooltip: the frames without it, at the first step and opaque. */
    struct appearance saved=desk_appearance; int saved_active=desk_appearance_active;
    ap_default(&desk_appearance,0); desk_appearance.effects|=AP_MENU_ANIMATION; desk_appearance_active=1;
    desk_damage_add(&d.damage,(struct desk_box){0,0,800,600},800,600); assert(!desk_redraw(&d));
    uint32_t *before=malloc(800*600*4), *first=malloc(800*600*4); assert(before && first);
    memcpy(before,d.pixels,800*600*4);
    struct desk_box clock=desk_shell_clock_box(&d);
    d.mouse_x=clock.x+2; d.mouse_y=clock.y+2; desk_shell_motion(&d);
    d.now_ns+=700000000ull; desk_shell_tick(&d);
    assert(d.sh.tooltip && d.sh.tooltip_shown_ns==d.now_ns && desk_tooltip_fade_step(&d)==1);
    assert(!desk_redraw(&d)); memcpy(first,d.pixels,800*600*4);
    unsigned steps=1;
    for (int k=0;k<20 && d.sh.tooltip_shown_ns;k++) {
        d.now_ns+=DESK_FRAME_NS; desk_shell_tick(&d);
        if (d.damage.count) steps++;
        assert(!desk_redraw(&d));
    }
    assert(!d.sh.tooltip_shown_ns && desk_tooltip_fade_step(&d)==SH_TIP_FADE_STEPS && steps>=SH_TIP_FADE_STEPS-1);
    /* Every pixel the fade still changes lies between the screen below and
     * the opaque tooltip, near the screen below (step 1 of 9); the rest (the
     * clock's hover highlight) is final at once. */
    unsigned tip=0;
    for (unsigned p=0;p<800*600;p++) {
        uint32_t a=before[p]&0xffffffu, b=d.pixels[p]&0xffffffu, f=first[p]&0xffffffu;
        if (f==b) continue;
        tip++;
        for (unsigned sh=0;sh<24;sh+=8) {
            int ca=(int)(a>>sh&255), cb=(int)(b>>sh&255), cf=(int)(f>>sh&255);
            int lo=ca<cb ? ca : cb, hi=ca<cb ? cb : ca;
            assert(cf>=lo-1 && cf<=hi+1 && abs(cf-ca)<=abs(cb-ca)/4+1);
        }
    }
    assert(tip>1000);
    /* Safe Mode: shown opaque at once. */
    desk_shell_motion(&d); d.mouse_x=400; d.mouse_y=300; desk_shell_motion(&d); d.now_ns+=700000000ull; desk_shell_tick(&d);
    assert(!d.sh.tooltip);
    d.safe_mode=1; d.mouse_x=clock.x+2; d.mouse_y=clock.y+2; desk_shell_motion(&d);
    d.now_ns+=700000000ull; desk_shell_tick(&d);
    assert(d.sh.tooltip && !d.sh.tooltip_shown_ns && desk_tooltip_fade_step(&d)==SH_TIP_FADE_STEPS);
    free(before); free(first);
    desk_appearance=saved; desk_appearance_active=saved_active;
    clean();
    puts("PASS fx-deskmotion2 the shell's own windows zoom (not the shutdown status); the tooltip fades in one step a refresh over the screen below, opaque in Safe Mode");
}
int main(int argc,char **argv)
{
    frames=argc>1 ? argv[1] : NULL;
    geometry(); windows(); cursors(); application_focus(); tab_navigation();
    motion2();
#ifdef DESK_CONSOLE_WINDOWS
    console_shortcuts();
#endif
#ifdef DESK_CURSOR_API
    puts("PASS interaction replay: eight resize directions, stepped screen limits, title maximize/restore, keyboard accept/cancel/resync, outlines, cascade, same-process close focus, modal owner, shortcuts, thirteen cursors and toolkit hit tests");
#else
    puts("PASS baseline interaction capture: current behaviour recorded; refinement assertions unavailable");
#endif
    return 0;
}
