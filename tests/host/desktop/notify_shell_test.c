/* fx-notify: the shell side of the notification service on the production
 * desktop (shell.c + shell_notify.h): N1 panel metrics and pixels, stacking
 * and queue, hover/pressed/focus states, timeouts paused by hover and idle,
 * critical persistence, actions and close reasons on the native channel,
 * Win32 NIN_* messages, full-screen suppression into the history panel,
 * settings saved only on change, review PNGs. SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 1024
#define H 768
#define MS 1000000ull
static struct desktop d;
static uint32_t pixels[W*H], portrait[256*256];
static unsigned sounds;
static const char *out;
static const uint32_t *icon(const char *name, unsigned size) { return du_icon_argb(du_icon_name(name),size); }
static void sound(struct desktop *desktop, unsigned event) { (void)desktop; (void)event; sounds++; }
static void composite(void) { desk_composite(&d,(struct desk_box){0,0,W,H}); }
static void frame(const char *name)
{
    char path[512]; snprintf(path,sizeof(path),"%s/%s-%dx%d-.xrgb",out,name,W,H);
    FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(pixels,4,W*H,f)==W*H); assert(!fclose(f));
}
static void tick(uint64_t ns) { d.now_ns+=ns; desk_shell_tick(&d); }
static void settle(void) { for (int k=0;k<10;k++) tick(40*MS); }   /* exit 120 ms, then entry 150 ms */
static unsigned panels(struct desk_box *boxes)
{
    struct desk_box all[SH_OVERLAYS]; unsigned n=desk_shell_occluders(&d,all), k=0;
    for (unsigned j=0;j<n;j++) if (all[j].w==300 && all[j].x==W-8-300) boxes[k++]=all[j];
    return k;
}
static uint32_t px(int x, int y) { return pixels[y*W+x]&0xffffffu; }
static int dark(uint32_t c) { return ((c>>16)&255)+((c>>8)&255)+(c&255) < 3*0x70; }
static void pointer(int x, int y) { d.mouse_x=x; d.mouse_y=y; desk_shell_motion(&d); }
static void press_at(int down, int line)
{ if (!desk_shell_button(&d,CIUKI_BUTTON_LEFT,down)) { fprintf(stderr,"press(%d) not consumed at line %d\n",down,line); abort(); } }
#define press(down) press_at(down,__LINE__)
static int near(uint32_t a, uint32_t b, int tolerance)
{
    for (int s=0;s<24;s+=8) { int x=(int)((a>>s)&255), y=(int)((b>>s)&255); if (abs(x-y)>tolerance) return 0; }
    return 1;
}
/* A v2 native client with a 120x80 window. */
static int client(int channel, int surface)
{
    struct ciuki_message m;
    fake_channel(channel); int i=desk_add_client(&d,channel); assert(i>=0);
    desk_message(&m,DESK_HELLO,4); m.data[0]=DESK_SHELL_VERSION; m.sender_pid=42; desk_receive(&d,i,&m);
    fake_surface(surface,120,80,0x305080u);
    desk_message(&m,DESK_CREATE_WINDOW,20); m.data[0]=DESK_SHELL_VERSION; m.sender_pid=42; m.fd_count=1; m.fds[0]=surface;
    desk_put32(m.data+4,120); desk_put32(m.data+8,80); desk_put32(m.data+12,4); memcpy(m.data+16,"Test",4);
    desk_receive(&d,i,&m); assert(d.clients[i].window);
    return i;
}
static void native(int i, const struct desk_notify_request *r)
{
    struct ciuki_message m[DESK_NOTIFY_MESSAGES];
    int n=desk_notify_messages(r,m); assert(n>0);
    for (int k=0;k<n;k++) { struct desk_packet p; m[k].sender_pid=42; assert(desk_parse(&m[k],1,NULL,&p)); desk_receive(&d,i,&m[k]); }
}
/* The NOTIFY_EVENTs the client received since mark: kind, value, key. */
static unsigned sent_mark;
static int next_event(unsigned *kind, unsigned *value, char *key, uint32_t *serial)
{
    for (int c=0;c<DESK_CLIENTS;c++) if (d.clients[c].channel>=0) desk_flush(&d,c);
    for (;sent_mark<fake_sent;sent_mark++) {
        const struct ciuki_message *m=&fake_messages[sent_mark];
        if (m->data[1]!=DESK_NOTIFY_EVENT) continue;
        struct desk_packet p; assert(desk_parse(m,0,NULL,&p));
        *kind=p.flags; *value=p.values[0]; *serial=p.serial; snprintf(key,24,"%s",p.title); sent_mark++;
        return 1;
    }
    return 0;
}
static char launched[64], launched_arg[200];
static int capture_launch(struct desktop *desktop,const struct desk_program *program)
{
    snprintf(launched,sizeof(launched),"%s",program->name);
    snprintf(launched_arg,sizeof(launched_arg),"%s",desktop->launch_arg ? desktop->launch_arg : "");
    return 4321;
}
static void clear_all(void)
{
    for (unsigned k=0;k<d.sh.notify.visible_count;k++) if (!d.sh.notify.visible[k].closing) nc_close(&d.sh.notify,d.sh.notify.visible[k].id,NC_DISMISSED,d.now_ns);
    d.sh.notify.queue_count=0; settle(); nc_history_clear(&d.sh.notify); settle();
    assert(!d.sh.notify.visible_count);
}

int main(int argc, char **argv)
{
    assert(argc==3); out=argv[1];
    FILE *f=fopen(argv[2],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    fake_reset(); desk_init(&d,&fake_ops,W,H); d.pixels=pixels; d.portrait=portrait; d.icon=icon; d.sound_event=sound;
    desk_shell_enable(&d); d.now_ns=1000*MS; d.hw_cursor=1;
    char cfg[8192]; assert(cfg_format(&d.sh.cfg,cfg,sizeof(cfg)) && !strstr(cfg,"notify_"));   /* defaults are not written */

    /* N1 metrics: the two notifications of the approved mockup. */
    desk_shell_notify_system(&d,SH_NOTIFY_UPDATE,NC_NORMAL,"CiukiOS Update",
        "A signed update for this computer is ready (2 files, 1.4 MB). It is installed at the next restart; the previous version stays available.",
        "restart","Restart now");
    tick(10*MS);
    desk_shell_notify(&d,"Network cable unplugged","The Ethernet adapter lost its link. Check the cable; the connection comes back by itself.",
                      DU_DLG_ICON_INFO,SH_NOTIFY_NETWORK);
    settle(); composite();
    struct desk_box b[8]; assert(panels(b)==2);
    struct desk_box net=b[0], upd=b[1];   /* newest on top */
    assert(net.x==W-8-300 && net.y==DESK_TOPBAR+6 && upd.y==net.y+net.h+8);
    assert(net.h>=62 && (net.h-32-30)%15==0 && upd.h>=62 && (upd.h-32-30)%15==0);   /* 32 + 15 per line + button row */
    for (unsigned k=0;k<2;k++) {
        struct desk_box p=k ? upd : net;
        assert(px(p.x,p.y+p.h/2)==0x5a606eu && px(p.x+p.w-1,p.y+p.h/2)==0x5a606eu &&
               px(p.x+p.w/2,p.y)==0x5a606eu && px(p.x+p.w/2,p.y+p.h-1)==0x5a606eu);          /* 1 px border */
        assert(near(px(p.x+4,p.y+1),0x6292d6u,3) && near(px(p.x+4,p.y+p.h-2),0x204c92u,3));     /* band gradient */
        assert(px(p.x+30,p.y+p.h-4)==0x466eaau && px(p.x+31,p.y+p.h-4)==0xfffbd6u);           /* separator, cream */
        int ink=0; for (int y=p.y+8;y<p.y+40;y++) for (int x=p.x+14;x<p.x+46;x++) ink|=px(x,y)!=0xfffbd6u && !near(px(x,y),0x6292d6u,40);
        assert(ink);                                                                          /* the 32 px icon at (14,8) */
        int title=0, above=0, body=0;
        for (int x=p.x+50;x<p.x+200;x++) {
            for (int y=p.y+8;y<=p.y+21;y++) title|=dark(px(x,y));
            for (int y=p.y+1;y<p.y+7;y++) above|=dark(px(x,y));
            for (int y=p.y+28;y<=p.y+43;y++) body|=dark(px(x,y));
        }
        assert(title && !above && body);                                                      /* title y=8, body y=28 */
        assert(px(p.x+p.w-16,p.y+9)==0x606060u && px(p.x+p.w-10,p.y+15)==0x606060u);           /* 7x7 close cross */
    }
    /* The button row: 20 px high, 10 px from the right edge, rounded, #80848C edge. */
    int by=upd.y+upd.h-26, right=upd.x+upd.w-10;
    assert(px(right-5,by)==0x80848cu && px(right-5,by+19)==0x80848cu && px(right-5,by+20)==0xfffbd6u);
    assert(px(right,by+10)==0x80848cu && px(right+1,by+10)==0xfffbd6u);   /* [bx, bx+bw] as the mockup */
    assert(px(right-5,by+1)==0xffffffu && px(right-5,by+10)!=0xfffbd6u);                       /* highlight, face */
    frame("notify-two");
    /* Word wrap: whole words on every line, no ellipsis before the last
     * visible line (lead review of notify-two-zoom: "...is rea..." on line 1). */
    {
        static const char *const update_text="A signed update for this computer is ready (2 files, 1.4 MB). It is installed at the next restart; the previous version stays available.";
        unsigned starts[6], lengths[6]; int more=1, width=0;
        int lines=desk_shell_notify_wrap(&d,update_text,starts,lengths,&more,&width);
        assert(lines>=2 && lines<=6 && !more && width==238);
        char joined[400]=""; size_t used=0;
        for (int k=0;k<lines;k++) {
            char line[200]; snprintf(line,sizeof(line),"%.*s",(int)lengths[k],update_text+starts[k]);
            assert(desk_text_measure(DESK_FONT_UI,line)<=width);
            assert(line[0]!=' ' && line[lengths[k]-1]!=' ');
            char after=update_text[starts[k]+lengths[k]]; assert(after==' ' || !after);   /* ends on a whole word */
            used+=(size_t)snprintf(joined+used,sizeof(joined)-used,"%s%s",k ? " " : "",line);
        }
        assert(!strcmp(joined,update_text));
        /* Seven lines' worth: six shown, the last ends on a whole word, then the ellipsis. */
        char long_text[512]; long_text[0]=0;
        for (int k=0;k<9;k++) strcat(long_text,"Seven words on each of these lines here. ");
        lines=desk_shell_notify_wrap(&d,long_text,starts,lengths,&more,&width);
        assert(lines==6 && more);
        char after=long_text[starts[5]+lengths[5]]; assert(after==' ');
        char last[200]; snprintf(last,sizeof(last),"%.*s\xe2\x80\xa6",(int)lengths[5],long_text+starts[5]);
        assert(desk_text_measure(DESK_FONT_UI,last)<=width);
        /* Pixels: each body line of the update panel on screen is exactly its
         * whole-word text painted alone (no ellipsis glyph, nothing cut). */
        lines=desk_shell_notify_wrap(&d,update_text,starts,lengths,&more,&width);
        static uint32_t scratch[300*24];
        for (int k=0;k<lines;k++) {
            char line[200]; snprintf(line,sizeof(line),"%.*s",(int)lengths[k],update_text+starts[k]);
            for (int i=0;i<300*24;i++) scratch[i]=0xfffbd6u;
            struct desk_paint sp={scratch,300,24,0,0,300,24};
            desk_paint_text(&sp,DESK_FONT_UI,50,16,line,0x282828u);
            int base=upd.y+39+15*k;
            for (int y=4;y<19;y++) for (int x=50;x<50+width;x++)   /* one 15 px pitch: baseline-12 .. +2 */
                if (px(upd.x+x,base-16+y)!=(scratch[y*300+x]&0xffffffu)) {
                    fprintf(stderr,"line %d \"%s\" differs at %d,%d\n",k,line,x,y-16); abort();
                }
        }
    }
    puts("PASS word wrap: whole words, the exact CiukiOS Update text intact, the ellipsis only after line 6");
    puts("PASS N1 metrics: 300 px at 8/6 px, band gradient, separator, border, icon, title/body rows, close cross, button");

    /* Hover pauses, pressed state, release invokes "Restart now". */
    pointer(right-20,by+10); tick(20000*MS);
    assert(panels(b)==2 && d.sh.notify.hover && d.sh.notify_part==3 /* NV_BUTTON0 */);
    /* Only the hovered panel was paused: the other one expired meanwhile. */
    assert(!d.sh.notify.visible[1].closing && d.sh.notify.visible[0].closing && d.sh.notify.visible[1].s.kind==SH_NOTIFY_UPDATE);
    composite(); frame("notify-hover");
    assert(px(right-5,by+10)==0xffffffu);                                                      /* hot face */
    press(1); composite(); frame("notify-pressed"); assert(px(right-5,by+10)==0xe0e0d8u);
    d.sh.want_power=0; press(0); assert(d.sh.want_power==1);                                    /* orderly restart */
    settle(); assert(!panels(b));
    puts("PASS hover pauses the timeout; hover, pressed and release states; Restart now requests the restart");
    clear_all(); d.sh.want_power=0;

    /* Stacking: four visible, the rest queued; newest first. */
    pointer(0,400);
    for (int k=0;k<6;k++) {
        char title[32], text[64]; snprintf(title,sizeof(title),"Notice %d",k+1); snprintf(text,sizeof(text),"Body of notice number %d.",k+1);
        desk_shell_notify(&d,title,text,k==2 ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
        if (k==0) { settle(); composite(); frame("notify-one"); }
    }
    settle(); composite(); frame("notify-four");
    assert(panels(b)==4 && d.sh.notify.queue_count==2 && !strcmp(d.sh.notification.title,"Notice 4"));
    for (int k=1;k<4;k++) assert(b[k].y==b[k-1].y+b[k-1].h+8);
    tick(8100*MS); settle();
    assert(panels(b)==2 && !strcmp(d.sh.notification.title,"Notice 6"));
    puts("PASS stacking: four panels 8 px apart, newest on top, two queued then shown after the timeout");
    clear_all();

    /* upd13c (owner 2026-12-02): the timeout runs without input too (no input for a minute: the panel still goes). */
    d.last_input_ns=d.now_ns; desk_shell_notify(&d,"Idle","Waiting for the user.",DU_DLG_ICON_INFO,SH_NOTIFY_DETAILS);
    settle(); tick(40000*MS); tick(60000*MS); settle(); assert(!panels(b));
    d.last_input_ns=0;
    /* Critical stays until dismissed (owner-approved N1); the close cross dismisses it. */
    desk_shell_notify_system(&d,SH_NOTIFY_POWER,NC_CRITICAL,"Battery critical","Save your work now.",NULL,NULL);
    settle(); tick(3600000*MS); settle(); assert(panels(b)==1);
    pointer(b[0].x+b[0].w-13,b[0].y+12); press(1); press(0); settle(); assert(!panels(b));
    puts("PASS timeouts: the countdown runs without input (upd13c); critical persists until its close cross");
    clear_all();

    /* Native channel: actions and close reasons back to the sender. */
    int i=client(10,20);
    struct desk_notify_request r={.serial=7,.urgency=1,.timeout_ms=-1,.app="NetSurf",.icon="document-save",.category="transfer.complete",
        .summary="Download complete",.body="ciukios.txt was saved in /Documents.",.action_count=2,
        .action_key={"open","folder"},.action_label={"Open","Show in folder"}};
    sent_mark=fake_sent; native(i,&r); settle(); composite(); frame("notify-native");
    assert(panels(b)==1 && !strcmp(d.sh.notification.title,"Download complete"));
    /* Review fx-notify (keys): with the program focused and the pointer
     * resting over the panel, no key is taken: typing loses nothing. */
    desk_focus(&d,i); assert(d.focus==i);
    pointer(b[0].x+100,b[0].y+30);
    static const int typed[]={DU_KEY_TAB,DU_KEY_ENTER,DU_KEY_SPACE,DU_KEY_ESC,0x1e,0x1f,DU_KEY_BACKSPACE};
    for (unsigned k=0;k<sizeof(typed)/sizeof(typed[0]);k++) {
        assert(!desk_shell_key(&d,typed[k],1)); assert(!desk_shell_key(&d,typed[k],0));
    }
    assert(panels(b)==1 && d.sh.notification.active && !d.sh.notify_focus);
    /* Clicking into the panel gives it the keys: press "Show in folder",
     * release on the body (no action), then Tab and Enter work its buttons. */
    pointer(b[0].x+b[0].w-20,b[0].y+b[0].h-16); press(1);
    pointer(b[0].x+100,b[0].y+30); press(0);
    assert(d.sh.notify_focus && d.sh.notify_focus_part==4 /* NV_BUTTON1 */ && panels(b)==1);
    assert(desk_shell_key(&d,DU_KEY_TAB,1) && d.sh.notify_focus_part==3); assert(desk_shell_key(&d,DU_KEY_TAB,1) && d.sh.notify_focus_part==4);
    assert(!desk_shell_key(&d,0x1e,1));   /* other keys still reach the program */
    composite(); frame("notify-focus");
    /* The focus leaves with the pointer, and comes back only with a click. */
    pointer(0,400); assert(!d.sh.notify_focus && !desk_shell_key(&d,DU_KEY_TAB,1));
    pointer(b[0].x+b[0].w-20,b[0].y+b[0].h-16); press(1); pointer(b[0].x+100,b[0].y+30); press(0);
    assert(desk_shell_key(&d,DU_KEY_ENTER,1));
    unsigned kind, value; char key[24]; uint32_t serial;
    assert(next_event(&kind,&value,key,&serial) && kind==DESK_NOTIFY_ACTION_INVOKED && value==1 && !strcmp(key,"folder") && serial==7);
    assert(next_event(&kind,&value,key,&serial) && kind==DESK_NOTIFY_CLOSED && value==NC_DISMISSED);
    settle();
    r.serial=8; r.action_count=0; native(i,&r); settle(); assert(panels(b)==1);
    pointer(b[0].x+150,b[0].y+30); press(1);   /* the body: "default" */
    assert(next_event(&kind,&value,key,&serial) && kind==DESK_NOTIFY_ACTION_INVOKED && value==255 && !strcmp(key,"default"));
    press(0); settle();
    r.serial=9; native(i,&r); settle(); pointer(0,400); tick(8100*MS); settle();
    while (next_event(&kind,&value,key,&serial) && (kind!=DESK_NOTIFY_CLOSED || serial!=9)) {}
    assert(kind==DESK_NOTIFY_CLOSED && value==NC_EXPIRED && serial==9);
    r.serial=10; r.timeout_ms=0; native(i,&r); settle();
    struct ciuki_message m; desk_message(&m,DESK_NOTIFY,12); m.data[0]=DESK_SHELL_VERSION; m.sender_pid=42;
    desk_put32(m.data+4,10); desk_put32(m.data+8,DESK_NOTIFY_CLOSE); desk_receive(&d,i,&m);
    assert(next_event(&kind,&value,key,&serial) && kind==DESK_NOTIFY_CLOSED && value==NC_CLOSED_BY_CALL && serial==10);
    /* replaces: same serial updates in place. */
    r.serial=11; r.timeout_ms=-1; native(i,&r); settle(); uint32_t id=d.sh.notification.id;
    r.replaces=11; r.body="Progress: 50%"; native(i,&r); settle();
    assert(d.sh.notification.id==id && !strcmp(d.sh.notification.text,"Progress: 50%") && panels(b)==1);
    puts("PASS native channel: ActionInvoked key/index, default body click, Closed expired/dismissed/by call, replaces in place, keyboard focus");
    clear_all();
    /* Review fx-notify (spoofing): the desktop names the sender; a program
     * cannot pose as CiukiOS Update, use its icon or offer "Restart now",
     * and renaming itself does not escape a mute. */
    snprintf(d.clients[i].application,sizeof(d.clients[i].application),"evilapp");
    struct desk_notify_request spoof={.serial=40,.urgency=2,.timeout_ms=-1,.app="CiukiOS Update",.icon="software-update-available",
        .summary="CiukiOS Update",.body="A signed update for this computer is ready. It is installed at the next restart.",
        .action_count=1,.action_key={"restart"},.action_label={"Restart now"}};
    sent_mark=fake_sent; native(i,&spoof); settle();
    assert(!panels(b));   /* the reserved action: refused */
    while (next_event(&kind,&value,key,&serial) && serial!=40) {}
    assert(serial==40 && kind==DESK_NOTIFY_CLOSED && value==NC_UNDEFINED);
    spoof.serial=41; spoof.action_count=0; native(i,&spoof); settle();
    assert(panels(b)==1);
    const struct nc_note *shown=&d.sh.notify.visible[0];
    assert(!strcmp(shown->s.summary,"evilapp: CiukiOS Update") && !strcmp(shown->s.app,"evilapp") && !strcmp(shown->s.sender,"evilapp"));
    assert(!shown->s.icon[0] && !(shown->s.flags&NC_F_SYSTEM));
    composite(); frame("notify-spoof");
    clear_all();
    snprintf(d.sh.cfg.notify_mute[0],sizeof(d.sh.cfg.notify_mute[0]),"evilapp"); desk_shell_notify_settings(&d);
    struct desk_notify_request renamed={.serial=42,.urgency=1,.timeout_ms=-1,.app="Totally Different",.summary="Hello",.body="Renamed sender."};
    native(i,&renamed); settle(); assert(!panels(b) && !d.sh.notify.history_count);   /* still muted */
    d.sh.cfg.notify_mute[0][0]=0; desk_shell_notify_settings(&d);
    renamed.serial=43; native(i,&renamed); settle(); assert(panels(b)==1);
    char who[80]; nv_label_for_test(&d.sh.notify.visible[0],who,sizeof(who)); assert(!strcmp(who,"Totally Different (evilapp)"));
    clear_all();
    puts("PASS identity: spoofed CiukiOS Update shown under the sender's identity, Restart now refused, mute survives renaming");

    /* Win32 balloons through the same queue: NIN_BALLOONSHOW / USERCLICK / TIMEOUT. */
    d.sh.program_tray[0].window=d.clients[i].window_id; d.sh.program_tray[0].id=5; d.sh.program_tray[0].callback=0x8001;
    snprintf(d.sh.program_tray[0].tip,sizeof(d.sh.program_tray[0].tip),"Player");
    struct desk_packet bp; memset(&bp,0,sizeof(bp)); bp.index=5; bp.serial=10000; bp.style=2;
    snprintf(bp.title,sizeof(bp.title),"Low battery"); snprintf(bp.argument,sizeof(bp.argument),"Plug in the charger.");
    assert(!desk_shell_program_balloon(&d,i,&bp)); assert(!desk_shell_program_balloon(&d,i,&bp));
    tick(1*MS); settle(); assert(panels(b)==1 && d.sh.program_balloon_count==1);   /* one balloon at a time */
    unsigned shows=0, clicks=0, timeouts=0;
    pointer(b[0].x+150,b[0].y+30); press(1); press(0); settle();
    tick(1*MS); settle(); pointer(0,400); tick(10100*MS); settle();
    /* The tray events wait in the window's queue (a Win32 window is a v3 client). */
    struct desk_client *cl=&d.clients[i];
    for (unsigned k=0;k<cl->tx_count;k++) {
        const struct ciuki_message *t=&cl->tx[(cl->tx_head+k)%DESK_TX_MAX];
        if (t->data[1]!=DESK_V3_TRAY_EVENT) continue;
        uint32_t event=desk_get32(t->data+24);
        shows+=event==0x402; clicks+=event==0x405; timeouts+=event==0x404;
    }
    cl->tx_count=0;
    assert(shows==2 && clicks==1 && timeouts==1);
    puts("PASS Win32 balloons: one at a time, NIN_BALLOONSHOW, USERCLICK on the body, TIMEOUT after 10 s");
    clear_all(); memset(&d.sh.program_tray[0],0,sizeof(d.sh.program_tray[0]));

    /* Full screen: popups go to the history, no sound; system critical still shows. */
    d.sh.lowres.memory.fullscreen=1; sounds=0;
    desk_shell_notify(&d,"Removable media","E: Disc inserted",DU_DLG_ICON_WARNING,SH_NOTIFY_MEDIA);
    settle(); assert(!panels(b) && d.sh.notify.history_count==1 && d.sh.notify.unread==1 && !sounds);
    desk_shell_notify_system(&d,SH_NOTIFY_POWER,NC_CRITICAL,"Battery critical","Save your work now.",NULL,NULL);
    settle(); assert(panels(b)==1 && sounds==1);
    d.sh.lowres.memory.fullscreen=0;
    pointer(b[0].x+b[0].w-13,b[0].y+12); press(1); press(0); settle();
    desk_shell_notify(&d,"Settings not saved","Read-only file system (30)",DU_DLG_ICON_ERROR,SH_NOTIFY_DETAILS);
    settle(); tick(8100*MS); settle();
    composite(); frame("notify-badge");
    struct desk_box tray=desk_shell_tray_icon_box(&d,SH_TRAY_NOTIFICATION);
    pointer(tray.x+3,tray.y+3); press(1); (void)desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(d.sh.notify_history_open && !d.sh.notify.unread);
    tick(10*MS); composite(); frame("notify-history");
    assert(d.sh.notify.history_count==3);   /* suppressed, dismissed and expired ones stay */
    puts("PASS full screen: suppressed into the history without sound, system critical shown; badge and history panel");


    /* Section 8: the print spooler's channel and the device inventory. */
    pointer(0,400); (void)desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); (void)desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(!d.sh.notify_history_open); clear_all();
    snprintf(d.programs[0].name,sizeof(d.programs[0].name),"printers"); snprintf(d.programs[1].name,sizeof(d.programs[1].name),"control");
    d.program_count=2; d.launch=capture_launch;
    struct desk_notify_request pr={.serial=1,.urgency=1,.timeout_ms=-1,.app="Printers",.icon="printer-error",.category="transfer.error",
        .summary="Printing failed",.body="\"Report.txt\" could not be printed on Office Laser. Open the printer to retry or cancel it.",
        .action_count=1,.action_key={"queue:2"},.action_label={"Open Printer"}};
    struct ciuki_message pm[DESK_NOTIFY_MESSAGES]; int pn=desk_notify_messages(&pr,pm); assert(pn>0);
    for (int k=0;k<pn;k++) { struct desk_packet p; assert(desk_parse(&pm[k],1,NULL,&p)); desk_shell_notify_service(&d,SH_NOTIFY_PRINT,&p); }
    settle(); assert(panels(b)==1 && !strcmp(d.sh.notification.title,"Printing failed"));
    composite(); frame("notify-print");
    { int bx=b[0].x+b[0].w-20, byy=b[0].y+b[0].h-16; pointer(bx,byy); press(1); press(0); }
    assert(!strcmp(launched,"printers") && !strcmp(launched_arg,"--queue=2"));
    settle();
    /* A service key that is not a queue is refused (the action stays the shell's own). */
    pr.serial=2; pr.action_key[0]="rm -rf"; pn=desk_notify_messages(&pr,pm);
    for (int k=0;k<pn;k++) { struct desk_packet p; assert(desk_parse(&pm[k],1,NULL,&p)); desk_shell_notify_service(&d,SH_NOTIFY_PRINT,&p); }
    settle(); assert(!panels(b));
    /* fx-updatedist: the Automatic Updates agent's channel: its notice opens CiukiOS Update on the update found, shows
     * the tray icon (its tooltip and click do the same), replaces the previous update notice, and only update: keys pass. */
    snprintf(d.programs[2].name,sizeof(d.programs[2].name),"update"); d.program_count=3;
    struct desk_notify_request ur={.serial=1,.urgency=1,.timeout_ms=-1,.app="CiukiOS Update",.icon="software-update-available",.category="system.update",
        .summary="Updates are available",.body="CiukiOS 1.0 Beta 2 is available. Click Download to download it.",
        .action_count=1,.action_key={"update:download"},.action_label={"Download"}};
    struct desk_box tray_before=desk_shell_tray_box(&d);
    assert(!d.sh.update_tray && !desk_shell_tray_icon_box(&d,SH_TRAY_UPDATE).w);
    pn=desk_notify_messages(&ur,pm);
    for (int k=0;k<pn;k++) { struct desk_packet p; assert(desk_parse(&pm[k],1,NULL,&p)); desk_shell_notify_service(&d,SH_NOTIFY_UPDATE,&p); }
    settle(); assert(panels(b)==1 && !strcmp(d.sh.notification.title,"Updates are available") && d.sh.update_tray==1);
    struct desk_box update_icon=desk_shell_tray_icon_box(&d,SH_TRAY_UPDATE);
    assert(update_icon.w==SH_TRAY_ICON_SIZE && desk_shell_tray_box(&d).w==tray_before.w+SH_TRAY_ICON_SIZE+SH_TRAY_GAP);
    assert(update_icon.x<desk_shell_tray_icon_box(&d,SH_TRAY_NETWORK).x && update_icon.x<desk_shell_tray_icon_box(&d,SH_TRAY_VOLUME).x);
    launched[0]=0; { int bx=b[0].x+b[0].w-20, byy=b[0].y+b[0].h-16; pointer(bx,byy); press(1); press(0); }
    assert(!strcmp(launched,"update") && !strcmp(launched_arg,"--page=install") && !d.sh.update_tray && desk_shell_tray_box(&d).w==tray_before.w);
    settle();
    /* Ready to install: replaces the available notice; the icon's tooltip says so and its click opens CiukiOS Update. */
    ur.serial=2; ur.summary="Updates are ready to install"; ur.body="CiukiOS 1.0 Beta 2 has been downloaded and checked. Click Install to install it.";
    ur.action_key[0]="update:install"; ur.action_label[0]="Install"; pn=desk_notify_messages(&ur,pm);
    for (int k=0;k<pn;k++) { struct desk_packet p; assert(desk_parse(&pm[k],1,NULL,&p)); desk_shell_notify_service(&d,SH_NOTIFY_UPDATE,&p); }
    settle(); assert(panels(b)==1 && d.sh.update_tray==2);
    unsigned live=0; for (unsigned k=0;k<d.sh.notify.history_count;k++) if (d.sh.notify.history[k].live && d.sh.notify.history[k].note.s.kind==SH_NOTIFY_UPDATE) live++;
    assert(live==1);
    composite(); frame("notify-update");
    update_icon=desk_shell_tray_icon_box(&d,SH_TRAY_UPDATE); pointer(update_icon.x+8,update_icon.y+8); tick(700*MS);
    { char tip[128]; assert(d.sh.tooltip==12); desk_shell_tooltip_text(&d,tip,sizeof(tip)); assert(!strcmp(tip,"Updates are ready to install")); }
    launched[0]=0; press(1); (void)desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);
    assert(!strcmp(launched,"update") && !strcmp(launched_arg,"--page=install") && !d.sh.update_tray);
    clear_all(); settle();
    /* A key of another service is refused on the update channel, and an update key on the spooler's. */
    ur.serial=3; ur.action_key[0]="queue:1"; pn=desk_notify_messages(&ur,pm);
    for (int k=0;k<pn;k++) { struct desk_packet p; assert(desk_parse(&pm[k],1,NULL,&p)); desk_shell_notify_service(&d,SH_NOTIFY_UPDATE,&p); }
    ur.serial=4; ur.action_key[0]="update:install"; pn=desk_notify_messages(&ur,pm);
    for (int k=0;k<pn;k++) { struct desk_packet p; assert(desk_parse(&pm[k],1,NULL,&p)); desk_shell_notify_service(&d,SH_NOTIFY_PRINT,&p); }
    settle(); assert(!panels(b) && !d.sh.update_tray);
    puts("PASS fx-updatedist: the Automatic Updates agent's notices open CiukiOS Update on its install page, show the tray icon "
         "with its tooltip and click, replace each other; another service's keys refused on each channel");
    static struct ciuki_device_record devices[3];
    devices[0]=(struct ciuki_device_record){.class_id=CIUKI_DEVICE_SOUND,.bus_type=CIUKI_BUS_PCI,.state=CIUKI_DEVICE_READY};
    snprintf(devices[0].name,sizeof(devices[0].name),"Ensoniq AudioPCI");
    devices[1]=(struct ciuki_device_record){.class_id=CIUKI_DEVICE_NETWORK,.bus_type=CIUKI_BUS_PCI,.state=CIUKI_DEVICE_READY};
    snprintf(devices[1].name,sizeof(devices[1].name),"Intel PRO/100"); snprintf(devices[1].driver,sizeof(devices[1].driver),"e100");
    devices[2]=(struct ciuki_device_record){.class_id=CIUKI_DEVICE_DISPLAY,.bus_type=CIUKI_BUS_PCI,.state=CIUKI_DEVICE_READY};
    desk_shell_notify_devices(&d,devices,3);
    settle(); assert(panels(b)==1 && !strcmp(d.sh.notification.title,"Driver missing") && strstr(d.sh.notification.text,"Ensoniq AudioPCI"));
    assert(!strstr(d.sh.notification.text,"Intel"));
    launched[0]=0; { int bx=b[0].x+b[0].w-20, byy=b[0].y+b[0].h-16; pointer(bx,byy); press(1); press(0); }
    assert(!strcmp(launched,"control") && !strcmp(launched_arg,"--panel=devices"));
    settle(); d.program_count=0; d.launch=NULL;
    puts("PASS sources: print failure opens the printer's queue, foreign service keys refused, driver missing opens Device Manager");
    /* Right click: "Don't show notifications from <app>" saves the mute once. */
    pointer(0,400);
    desk_shell_notify(&d,"Network","The network cable is connected.",DU_DLG_ICON_INFO,SH_NOTIFY_NETWORK);
    settle(); assert(panels(b)==1);
    d.sh.want_save=0; pointer(b[0].x+150,b[0].y+30); assert(desk_shell_button(&d,CIUKI_BUTTON_RIGHT,1));
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_NOTIFY);
    assert(!d.sh.want_save);   /* opening the menu writes nothing */
    struct sh_menu *menu=&d.sh.menus[0]; int row=-1;
    for (int k=0;k<menu->count;k++) if (strstr(menu->items[k].label,"Don't show notifications from Network")) row=k;
    assert(row>=0);
    for (int y=menu->box.y;y<menu->box.y+menu->box.h && menu->hot!=row;y++) pointer(menu->box.x+30,y);
    assert(menu->hot==row); (void)desk_shell_button(&d,CIUKI_BUTTON_LEFT,1); (void)desk_shell_button(&d,CIUKI_BUTTON_LEFT,0); assert(!d.sh.levels);
    assert(d.sh.want_save==1 && !strcmp(d.sh.cfg.notify_mute[0],"Network"));
    assert(cfg_format(&d.sh.cfg,cfg,sizeof(cfg)) && strstr(cfg,"notify_mute=Network\n"));
    struct ciuki_settings parsed; cfg_defaults(&parsed); assert(cfg_parse(&parsed,cfg,strlen(cfg))>=0 && !strcmp(parsed.notify_mute[0],"Network"));
    settle(); d.sh.want_save=0;
    desk_shell_notify(&d,"Network","The network cable is disconnected.",DU_DLG_ICON_INFO,SH_NOTIFY_NETWORK);
    settle(); assert(!panels(b) && !d.sh.want_save);   /* muted: nothing shown, nothing written */
    puts("PASS mute from the right-click menu: saved once with the settings, later posts from that app dropped");
    /* A progress update replaces its own drive's card, remains visible and
     * silent, and never builds a notification history full of percentages. */
    clear_all();unsigned before_scan_sounds=sounds;
    desk_shell_notify_system(&d,SH_NOTIFY_SCANDISK,NC_NORMAL,"ScanDisk","Checking D: - 20%","skip:D","Skip");
    settle();assert(panels(b)==1);
    uint32_t scan_id=d.sh.notify.visible[0].id;
    assert(d.sh.notify.visible[0].s.token==35 && d.sh.notify.visible[0].s.timeout_ms==0);
    desk_shell_notify_system(&d,SH_NOTIFY_SCANDISK,NC_NORMAL,"ScanDisk","Checking D: - 40%","skip:D","Skip");
    settle();assert(panels(b)==1 && d.sh.notify.visible[0].id==scan_id);
    assert(strstr(d.sh.notify.visible[0].s.body,"40%"));
    desk_shell_notify_system(&d,SH_NOTIFY_SCANDISK,NC_NORMAL,"ScanDisk","Checking E: - 10%","skip:E","Skip");
    settle();assert(panels(b)==2 && sounds==before_scan_sounds);
    assert(d.sh.notify.visible[0].s.token==36 && !strcmp(d.sh.notify.visible[0].s.actions[0].label,"Skip"));
    assert(!d.sh.notify.history_count);
    /* fx-areafix2 item 2: the result replaces the progress card, expires
     * after the default 8 s and stays in the history (trial upd12j: the
     * "finished checking" card stayed for minutes). */
    pointer(0,400);
    desk_shell_notify_system(&d,SH_NOTIFY_SCANDISK,NC_NORMAL,"ScanDisk","ScanDisk has finished checking drive D:.","open:D","Open");
    settle();assert(panels(b)==2);
    int finished=-1; for (unsigned k=0;k<d.sh.notify.visible_count;k++) if (d.sh.notify.visible[k].id==scan_id) finished=(int)k;
    assert(finished>=0 && d.sh.notify.visible[finished].s.timeout_ms==-1 && !(d.sh.notify.visible[finished].s.flags&NC_F_TRANSIENT));
    assert(d.sh.notify.history_count==1 && d.sh.notify.history[0].note.id==scan_id);
    d.last_input_ns=d.now_ns; tick(8100*MS); settle();
    for (unsigned k=0;k<d.sh.notify.visible_count;k++) assert(d.sh.notify.visible[k].id!=scan_id);
    assert(d.sh.notify.history_count==1 && strstr(d.sh.notify.history[0].note.s.body,"finished checking"));
    d.last_input_ns=0;
    clear_all();
    return 0;
}
