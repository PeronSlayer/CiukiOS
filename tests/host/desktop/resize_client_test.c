/* CONFIGURE supersession and allocation lifetime in production client glue.
 * Called from deskui_test; SPDX-License-Identifier: MIT */
#include "resize_transport.h"
#include "../../../apps/libdeskui/deskui.h"
#include <ciuki/surface.h>
#include "../../../apps/libdeskui/clipboard.h"
#include "../../../apps/libdeskui/clipstore.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
static struct clip_store closing_clipboard;
static unsigned closing_rendered;
static int closing_transport(void *ctx,struct desk_clip_wire *w,const void *data,struct desk_clip_wire *r,void **out)
{ return clip_request(ctx,55,w,data,r,out); }
static void closing_producer(void *ctx,unsigned event,unsigned format)
{
    (void)format; struct du_window *w=ctx;
    assert(event==DESK_CLIP_RELEASE && w->closing==1 && !w->closed);
    static const unsigned char text[]={'o',0,'k',0,0,0};
    assert(!du_clip_open() && !du_clip_put(13,text,sizeof(text)) && !du_clip_close()); closing_rendered++;
}
static void configured(unsigned w,unsigned h,unsigned serial,int committed)
{
    struct ciuki_message m; desk_message(&m,DESK_CONFIGURE,20);
    m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR;
    desk_put32(m.data+4,w);desk_put32(m.data+8,h);desk_put32(m.data+12,serial);
    desk_put32(m.data+16,committed?DESK_CONFIGURE_COMMITTED:0);rt_push(&m);
}
static void drain(void)
{ struct ciuki_message m; while(rt_pop(&m)) for(unsigned i=0;i<m.fd_count;i++) rt_close(m.fds[i]); }
static void open_window(struct du_window *w,struct du_ui *u)
{
    rt_reset(); assert(!du_window_open_resizable(w,u,3,400,300,"Resize",200,160)); drain();
    du_add(u,DU_EDIT,1,(struct du_rect){8,30,200,24},"Ciuki");du_focus(u,1);
    configured(400,300,0,1); assert(du_window_turn(w,1)==1); drain();
    assert(rt_surfaces()==1 && rt_mappings()==1 && rt_handles()==1);
}
static unsigned power_seen;
static int power_event(struct du_window *w,uint32_t event,uint32_t flags,void *ctx)
{ (void)w;(void)ctx;assert(flags==1 || event!=0);power_seen++;return event!=0; }
static void rt_power_tests(void)
{
    static struct du_window w;static struct du_ui u;open_window(&w,&u);w.power_event=power_event;
    for(unsigned event=0;event<=18;event+=event==0?4:event==4?3:event==7?3:8) {
        struct ciuki_message msg;desk_message(&msg,DESK_POWER_EVENT,16);msg.data[0]=DESK_SHELL_VERSION;msg.data[2]=DESK_RESIZE_MINOR;
        desk_put32(msg.data+4,event+1);desk_put32(msg.data+8,event);desk_put32(msg.data+12,event==0);
        rt_push(&msg);assert(du_window_turn(&w,event+10)==1);
        unsigned replies=0;
        while(rt_pop(&msg)) if(msg.data[1]==DESK_POWER_REPLY) {
            assert(desk_get32(msg.data+4)==event+1);
            assert(desk_get32(msg.data+8)==(replies?event!=0:2));replies++;
        }
        assert(replies==2);
    }
    assert(power_seen==5);du_window_destroy(&w);rt_reset();
}
static unsigned dpi_activations;
static void dpi_event(struct du_ui *ui,const struct du_event *event,void *arg)
{ (void)ui;(void)arg; if(event->type==DU_EV_ACTIVATE && event->id==77) dpi_activations++; }
static void dpi_windows(void)
{
    static const unsigned dpi_values[]={96,120,144,192,48};
    for(unsigned n=0;n<sizeof(dpi_values)/sizeof(*dpi_values);n++) {
        uint64_t now=du_now(); (void)desk_theme_poll(DESK_SETTINGS_PATH,now);
        struct appearance a; ap_default(&a,0); a.dpi=(uint16_t)dpi_values[n]; desk_appearance_apply(&a);
        struct du_window w; struct du_ui u; rt_reset();
        assert(!du_window_open_resizable(&w,&u,3,401,301,"DPI",201,151)); drain();
        assert(w.info.width==(401*dpi_values[n]+48)/96 && w.info.height==(301*dpi_values[n]+48)/96);
        assert(u.canvas.width==401 && u.canvas.height==301);
        du_add(&u,DU_BUTTON,77,(struct du_rect){50,60,80,24},"DPI hit target"); u.event=dpi_event;
        struct du_widget *edit=du_add(&u,DU_EDIT,78,(struct du_rect){50,95,100,24},"DPI caret");
        assert(edit);edit->cursor=edit->anchor=3;du_focus(&u,78);
        configured(w.info.width,w.info.height,0,1); assert(du_window_turn(&w,now)==1);
        struct du_rect logical=du_active_text_caret(&u);struct ciuki_message packet;unsigned caret_count=0;
        while (rt_pop(&packet)) {
            if (packet.data[1]==DESK_TEXT_CARET) {
                caret_count++;assert(desk_get32(packet.data+4)==(unsigned)((int64_t)logical.x*w.info.width/401));
                assert(desk_get32(packet.data+8)==(unsigned)((int64_t)logical.y*w.info.height/301));
                assert(desk_get32(packet.data+12)>0 && desk_get32(packet.data+16)>0);
            }
            for (unsigned k=0;k<packet.fd_count;k++)rt_close(packet.fds[k]);
        }
        assert(caret_count==1);
        unsigned before=dpi_activations;
        struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.monotonic_ns=now+1,
            .value=(int)(60*w.info.width/401),.value2=(int)(70*w.info.height/301)};
        struct ciuki_message message; desk_event_message(&message,DESK_MOTION,&e);
        message.data[0]=DESK_SHELL_VERSION; message.data[2]=DESK_RESIZE_MINOR; rt_push(&message);
        e.type=CIUKI_INPUT_BUTTON; e.code=CIUKI_BUTTON_LEFT; e.value=1; e.value2=0;
        desk_event_message(&message,DESK_BUTTON,&e); message.data[0]=DESK_SHELL_VERSION; message.data[2]=DESK_RESIZE_MINOR; rt_push(&message);
        e.value=0; desk_event_message(&message,DESK_BUTTON,&e); message.data[0]=DESK_SHELL_VERSION; message.data[2]=DESK_RESIZE_MINOR; rt_push(&message);
        assert(du_window_turn(&w,now+2)==1); drain(); assert(dpi_activations==before+1);
        w.present_pending=0; w.swap_sent=0; w.present_rendered=0;
        u.canvas.pixels[0]=0x123456; u.canvas.pixels[401*301-1]=0xabcdef;
        du_window_present(&w);
        assert(w.pixels[0]==0x123456);
        assert(w.pixels[(size_t)(w.info.height-1)*(w.info.stride/4)+w.info.width-1]==0xabcdef);
        du_window_destroy(&w); assert(!rt_surfaces() && !rt_mappings() && !rt_handles());
        desk_theme_use(DESK_THEME_DEFAULT);
    }
    puts("PASS G23 toolkit DPI: 48/96/120/144/192, logical layout, physical surfaces, pointer hit targets, scaled presentation and lifetime");
}
static void rt_topmost_flags(void)
{
    static struct du_window w;static struct du_ui u;open_window(&w,&u);
    assert(du_window_set_flags(&w,4)==-1 && !w.count);
    rt_block=1;assert(!du_window_set_flags(&w,DU_WINDOW_TOPMOST|DU_WINDOW_TOPMOST_MENU));
    assert(du_window_turn(&w,2)==1 && w.count==1);
    rt_block=0;assert(du_window_turn(&w,3)==1);
    struct ciuki_message msg;assert(rt_pop(&msg));struct desk_packet p;
    assert(msg.data[1]==DESK_SET_WINDOW_FLAGS && desk_parse(&msg,1,NULL,&p) && p.flags==DESK_NATIVE_FLAGS);
    assert(!rt_pop(&msg));
    assert(!du_window_set_flags(&w,0) && du_window_turn(&w,4)==1 && rt_pop(&msg));
    assert(desk_parse(&msg,1,NULL,&p) && !p.flags && !rt_pop(&msg));
    du_window_destroy(&w);assert(!rt_surfaces() && !rt_mappings() && !rt_handles());
    puts("PASS fx-topmost toolkit: flags, invalid mask, backpressure, wire request and clear");
}
static void typeahead_event(struct du_ui *u,const struct du_event *e,void *ctx)
{
    (void)ctx;
    if (e->type==DU_EV_KEY && e->key==DU_KEY_F2)
        du_input_box(u,900,"Typeahead","Name:","");
}
static void rt_creation_typeahead(void)
{
    struct du_window w; struct du_ui u; rt_reset();
    assert(!du_window_open_resizable(&w,&u,3,400,300,"Typeahead",200,160)); drain();
    du_add(&u,DU_EDIT,1,(struct du_rect){8,30,200,24},"");
    du_add(&u,DU_EDIT,2,(struct du_rect){8,60,200,24},""); du_focus(&u,1);
    u.event=typeahead_event;
    configured(400,300,0,1);
    const unsigned scans[]={0x1e,DU_KEY_TAB,0x30,DU_KEY_F2,0x2e};
    const unsigned ms[]={0,50,200,201,202};
    for (unsigned k=0;k<5;k++) for (unsigned down=0;down<2;down++) {
        struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)scans[k],
            .value=!down,.monotonic_ns=1000000000ull+(uint64_t)ms[k]*1000000};
        struct ciuki_message m; desk_event_message(&m,DESK_KEY,&e);
        m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR; rt_push(&m);
    }
    assert(!w.present_rendered && du_window_turn(&w,1203000000ull)==1);
    assert(!strcmp(du_get(&u,1)->text,"a") && !strcmp(du_get(&u,2)->text,"b"));
    assert(u.dialog.kind==DU_DLG_INPUT);
    assert(!strcmp(u.dialog.items[u.dialog.focus].text,"c"));
    drain(); du_window_destroy(&w); rt_reset();
    puts("PASS fx-inputlat toolkit: first-turn 0/50/200 ms field navigation and key-opened modal typeahead");
}
static unsigned caret_messages(struct desk_packet *last)
{
    struct ciuki_message m;unsigned count=0;
    while (rt_pop(&m)) if (m.data[1]==DESK_TEXT_CARET) { assert(desk_parse(&m,1,NULL,last));count++; }
    return count;
}
static void native_caret_channel(void)
{
    struct du_window w;struct du_ui u;open_window(&w,&u);
    struct du_widget *edit=du_get(&u,1);struct desk_packet p;
    edit->cursor=edit->anchor=1;du_invalidate(&u,edit->box);
    assert(du_window_turn(&w,2)==1 && caret_messages(&p)==1 && p.width==1);
    int first=p.x;assert(du_window_turn(&w,3)==1 && !caret_messages(&p));
    edit->cursor=edit->anchor=3;du_invalidate(&u,edit->box);
    assert(du_window_turn(&w,4)==1 && caret_messages(&p)==1 && p.x>first);
    /* Blink never hides the logical text target or emits a new caret packet. */
    u.input_caret_on=0;du_invalidate(&u,edit->box);
    assert(du_window_turn(&w,5)==1 && !caret_messages(&p));
    struct ciuki_message focus;desk_message(&focus,DESK_FOCUS,8);focus.data[0]=DESK_SHELL_VERSION;focus.data[2]=DESK_RESIZE_MINOR;
    rt_push(&focus);assert(du_window_turn(&w,6)==1 && caret_messages(&p)==1 && !p.width);
    desk_put32(focus.data+4,1);rt_push(&focus);
    assert(du_window_turn(&w,7)==1 && caret_messages(&p)==1 && p.width);
    edit->hidden=1;du_invalidate(&u,edit->box);
    assert(du_window_turn(&w,8)==1 && caret_messages(&p)==1 && !p.width);
    du_window_destroy(&w);rt_reset();
    puts("PASS native caret transport: edit navigation, focus, hide, blink and idle silence");
}
/* The boot-159 first frame spent 31 ms comparing/splitting/copying after
 * 104 ms rendering. Only the server's explicit hidden-surface handshake
 * permits direct drawing; retained pixels must still equal the completed
 * surface for subsequent partial paints and scrolls. */
static void first_paint_tests(void)
{
    extern unsigned rt_compared_rows;
    for (unsigned safe=0;safe<2;safe++) {
        struct du_window w; struct du_ui u;
        rt_reset(); assert(!du_window_open_resizable(&w,&u,3,400,300,"First paint",200,160)); drain();
        du_add(&u,DU_BUTTON,17,(struct du_rect){8,30,120,24},"First frame");
        struct ciuki_message m; desk_message(&m,DESK_CONFIGURE,20);
        m.data[0]=DESK_SHELL_VERSION; m.data[2]=DESK_RESIZE_MINOR;
        desk_put32(m.data+4,400); desk_put32(m.data+8,300);
        desk_put32(m.data+16,DESK_CONFIGURE_COMMITTED|(safe ? DESK_CONFIGURE_FIRST_PAINT : 0));
        if (safe) { u.scroll_note_count=1; u.scroll_note_lost=1; }
        rt_push(&m); rt_compared_rows=0;
        assert(du_window_turn(&w,1)==1);
        assert(!u.scroll_note_count && !u.scroll_note_lost);
        assert(safe ? rt_compared_rows==0 : rt_compared_rows>0);
        assert(u.canvas.pixels==w.back && !memcmp(w.back,w.pixels,400*300*4));
        drain(); rt_compared_rows=0; u.dirty=1;
        assert(du_window_turn(&w,2)==1 && rt_compared_rows>0);
        du_window_destroy(&w); assert(!rt_surfaces() && !rt_handles() && !rt_mappings());
    }
    puts("PASS fx-uiperf round 4 first paint: hidden surface skips compare/split; exposed surface and later paints buffered; retained pixels exact");
}
void rt_client_tests(void)
{
    first_paint_tests();
    native_caret_channel();
    rt_creation_typeahead();
    rt_topmost_flags();
    static struct du_window w; static struct du_ui u;
    rt_reset();
    assert(du_window_open(&w,&u,3,400,300,"\xc0\xaf")==-1 && errno==EINVAL);
    assert(!rt_surfaces() && !rt_handles() && !rt_mappings());
    rt_epipe=1;
    assert(du_window_open(&w,&u,3,400,300,"Task Manager")==-1 && errno==EPIPE);
    assert(!rt_surfaces() && !rt_handles() && !rt_mappings() && !w.back && !w.completion);
    rt_reset();
    puts("PASS fx-taskmgr toolkit startup: malformed title refused locally, EPIPE frees buffers, completion and surface without caller cleanup");
    rt_power_tests();
    open_window(&w,&u);
    u.mouse_x=15; u.mouse_y=40;
    assert(du_window_turn(&w,2)==1);
    struct ciuki_message cursor_request;
    assert(rt_pop(&cursor_request) && cursor_request.data[1]==DESK_SET_CURSOR && desk_get32(cursor_request.data+4)==DESK_CURSOR_TEXT);
    assert(du_window_turn(&w,3)==1 && !rt_pop(&cursor_request));
    u.mouse_y=10; rt_block=1; assert(du_window_turn(&w,4)==1 && w.count==1);
    rt_block=0; assert(du_window_turn(&w,5)==1 && rt_pop(&cursor_request));
    assert(cursor_request.data[1]==DESK_SET_CURSOR && desk_get32(cursor_request.data+4)==DESK_CURSOR_ARROW);
    uint32_t *old=w.pixels; int oldfd=w.surface;
    rt_block=1; configured(500,350,1,0); assert(du_window_turn(&w,2)==1);
    assert(w.replacement && !w.swap_sent && rt_surfaces()==2 && rt_mappings()==2);
    uint32_t snapshot=old[0];
    configured(600,440,2,0); assert(du_window_turn(&w,3)==1);
    assert(w.configure_serial==2 && w.info.width==600 && w.old_surface==oldfd && rt_surfaces()==2);
    assert(old[0]==snapshot && du_focused(&u)==1 && !strcmp(du_get(&u,1)->text,"Ciuki"));
    rt_block=0; assert(du_window_turn(&w,4)==1 && w.swap_sent);
    struct ciuki_message m; assert(rt_pop(&m) && m.fd_count==1 && desk_get32(m.data+20)==2);
    assert(ciuki_surface_map(m.fds[0],PROT_READ|PROT_WRITE)==MAP_FAILED);
    rt_close(m.fds[0]); assert(!rt_pop(&m));
    /* A newer request waits for the sent swap's confirmation: no third surface. */
    configured(700,460,3,0); assert(du_window_turn(&w,5)==1);
    assert(w.request_serial==3 && rt_surfaces()==2 && w.info.width==600 && old[0]==snapshot);
    configured(600,440,2,1); assert(du_window_turn(&w,6)==1);
    assert(w.info.width==700 && w.swap_sent && rt_surfaces()==2 && w.old_info.width==600);
    assert(rt_pop(&m) && desk_get32(m.data+20)==3); rt_close(m.fds[0]);
    configured(700,460,3,1); assert(du_window_turn(&w,7)==1); drain();
    assert(!w.replacement && rt_surfaces()==1 && rt_mappings()==1 && rt_handles()==1);
    assert(!du_file_dialog(&u,900,0,"Open","/","",NULL,NULL));
    assert(u.dialog.places && u.dialog.entries);
    du_window_destroy(&w); assert(!rt_surfaces() && !u.dialog.kind && !u.dialog.places && !u.dialog.entries);
    /* Cursor requests use the production FIFO and suppress unchanged shapes. */
    open_window(&w,&u); u.mouse_x=300; u.mouse_y=200;
    for (unsigned shape=1;shape<DESK_CURSOR_COUNT;shape++) {
        du_cursor(&u,shape); assert(du_window_turn(&w,shape+20)==1);
        assert(rt_pop(&m) && m.data[1]==DESK_SET_CURSOR && desk_get32(m.data+4)==shape);
        struct desk_packet p; assert(desk_parse(&m,1,NULL,&p) && p.flags==shape && !m.fd_count);
        assert(!rt_pop(&m)); assert(du_window_turn(&w,shape+40)==1 && !rt_pop(&m));
    }
    du_window_destroy(&w); assert(!rt_surfaces());
    /* Same-turn proposals allocate only the newest; disconnect cleans pending state. */
    open_window(&w,&u); rt_block=1;
    configured(500,350,1,0);configured(650,420,2,0);assert(du_window_turn(&w,2)==1);
    assert(w.configure_serial==2 && rt_surfaces()==2);
    rt_eof=1;assert(!du_window_turn(&w,3));du_window_destroy(&w);assert(!rt_surfaces());
    /* Transient allocation/map failure keeps the old surface usable, then
     * retries the retained proposal and releases the old surface on commit. */
    for(int map=0;map<2;map++) {
        open_window(&w,&u); rt_fail_create=!map;rt_fail_map=map;
        configured(500,350,1,0);assert(du_window_turn(&w,2)==1);
        assert(!w.closed && !w.error && w.request_serial==1);
        assert(rt_surfaces()==1 && rt_handles()==1 && w.info.width==400);
        rt_fail_create=rt_fail_map=0;assert(du_window_turn(&w,3)==1);drain();
        assert(w.swap_sent && w.info.width==500 && rt_surfaces()==2);
        configured(500,350,1,1);assert(du_window_turn(&w,4)==1);drain();
        assert(!w.closed && !w.error && rt_surfaces()==1);
        du_window_destroy(&w);assert(!rt_surfaces());
    }
    /* A normal close must render promised data before CLOSE drops the
     * transport; destructor-only rendering runs after w->closed is set. */
    open_window(&w,&u); clip_init(&closing_clipboard);
    du_clip_bind(closing_transport,&closing_clipboard); du_clip_producer_bind(closing_producer,&w);
    assert(!du_clip_open() && !du_clip_empty() && !du_clip_delay(13) && !du_clip_close());
    du_window_close(&w); assert(!du_window_turn(&w,100) && w.closed && closing_rendered==1);
    assert(!closing_clipboard.owner && closing_clipboard.items[0].format==13 && closing_clipboard.items[0].bytes==6);
    du_window_destroy(&w); assert(!rt_surfaces()); clip_destroy(&closing_clipboard);
    puts("PASS G5b native window close renders delayed data before closing its channel");
    rt_reset();
    puts("PASS deskui resize transport: supersession, backpressure, in-flight serials, read-only transfers, EOF/failure cleanup, bounded surfaces, cursor FIFO and unchanged-shape suppression");
    dpi_windows();
}
