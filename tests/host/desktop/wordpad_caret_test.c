/* SPDX-License-Identifier: MIT
 * Actual WordPad input/layout -> native transport -> desktop Magnifier. */
#include "replay_base.h"
#include "resize_transport.h"
#define main wordpad_application_suite
#include "wordpad_test.c"
#undef main
static struct desktop desktop;
static struct du_window window;
static int client;
static unsigned packets;
static void drain(void)
{
    struct ciuki_message m;
    while (rt_pop(&m)) {
        if (m.data[1]==DESK_TEXT_CARET) packets++;
        desk_receive(&desktop,client,&m);
    }
    desk_flush(&desktop,client);
}
static void turn(void)
{
    desktop.now_ns=mono_ns+=20000000;
    assert(du_window_turn(&window,mono_ns)>0);drain();
    desk_scene_reconcile(&desktop);
}
static void tracked(void)
{
    struct du_rect r=du_active_text_caret(&ui);
    assert(r.w==1 && r.h>0);
    struct desk_client *c=&desktop.clients[client];
    assert(c->text_caret.x==r.x && c->text_caret.y==r.y && c->text_caret.h==r.h);
    struct desk_box b=desk_content(c);
    assert(desktop.acc.mag_shown);
    assert(desktop.acc.mag_source.x+desktop.acc.mag_source.w/2==b.x+r.x);
    assert(desktop.acc.mag_source.y+desktop.acc.mag_source.h/2==b.y+r.y+r.h/2);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    rt_reset();fs_reset();
    desk_init(&desktop,&rt_ops,1024,768);desk_shell_enable(&desktop);
    desktop.now_ns=mono_ns;desktop.pixels=calloc(1024*768,4);assert(desktop.pixels);
    desktop.sh.cfg.access.mag_on=1;desktop.sh.cfg.access.mag_follow=ACC_MAG_TEXT;
    desktop.sh.cfg.access.mag_level=3;desktop.sh.cfg.access.mag_percent=20;
    client=desk_add_client(&desktop,3);assert(client>=0);
    assert(!du_window_open(&window,&ui,3,NW,NH,"WordPad"));drain();drain();
    /* fx-suitereds: since fx-gap61 round 3 (b51223ea2) wp_refresh reads the Clipboard for Edit > Paste Special on
     * every refresh (paste_state). The desktop here runs only between turns and cannot answer the window's blocking
     * clipboard calls (each waited out its 3 s deadline: the test timed out); the Clipboard is the desktop's own
     * store (clipstore.c, clip_request) served synchronously, as wordpad_test.c's Paste tests do. */
    clip_init(&cstore);du_clip_bind(ctransport,&cstore);cclient=1;
    app.fs=&fake_fs;app.draw=&fake_draw;app.now=host_now;app.a4=1;
    assert(!wp_attach(&app,&ui));turn();turn();
    desk_move(&desktop,client,240,180);desk_focus(&desktop,client);turn();
    struct desk_box fixed=desktop.clients[client].frame;
    unsigned before=packets;type("Hello");turn();assert(packets>before);tracked();
    struct access_mag_box first=desktop.acc.mag_source;
    press(0x147);turn();tracked();assert(desktop.acc.mag_source.x!=first.x);
    for(unsigned i=0;i<55;i++) { type("A long line of text\n");turn(); }
    assert(app.top>0);tracked();
    before=packets;press(0x148);turn();tracked();assert(packets>before);
    assert(!memcmp(&fixed,&desktop.clients[client].frame,sizeof(fixed)));
    /* Wheel scrolling can hide the caret, then keyboard navigation reveals it. */
    struct du_event wheel={.type=DU_EV_POINTER,.id=W_DOC,.index=DU_POINTER_WHEEL,.x=20};
    wp_event(&ui,&wheel,&app);turn();assert(!desktop.clients[client].text_caret.w);
    press(0x14f);turn();tracked();
    before=packets;for(unsigned i=0;i<8;i++)turn();assert(packets==before);
    /* Blink, selection, preview, focus and menu/dialog overlays must not invent targets. */
    app.caret_on=0;turn();tracked();
    SHIFT(0x14b);turn();assert(!desktop.clients[client].text_caret.w);
    press(0x14d);turn();tracked();
    cmd(M_PREVIEW);turn();assert(!desktop.clients[client].text_caret.w);
    cmd(M_PV_CLOSE);turn();tracked();
    du_window_focus(&ui,0);turn();assert(!desktop.clients[client].text_caret.w);
    du_window_focus(&ui,1);turn();tracked();
    wp_detach(&app);du_window_destroy(&window);desk_drop_client(&desktop,client);
    du_clip_bind(NULL,NULL);clip_destroy(&cstore);
    free(desktop.pixels);fs_reset();assert(!rt_surfaces() && !rt_mappings() && !rt_handles());
    puts("PASS WordPad caret packets and Magnifier: typing, navigation, scrolling, fixed window, preview, focus, selection, idle");
    return 0;
}
