/* SPDX-License-Identifier: MIT
 * Actual registered nsfb surface, with OS boundaries replaced by v3 fixtures. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <libnsfb.h>
#include <libnsfb_plot.h>
#include "sdk/netsurf/port/surface.h"
#include "sdk/netsurf/port/budget.h"
#include "apps/libdeskui/clipboard.h"
#include "apps/libdeskui/clipstore.h"
#include "netsurf/clipboard.h"
#include "sdk/netsurf/port/clipboard.inc"
void (*ciuki_ui_pump)(void);   /* budget.c's hook; the surface installs its pump */
static unsigned live,unmaps,resize_calls,sends,pongs;
static struct ciuki_message fifo[128];
static unsigned fifo_head,fifo_count;
static int available,recv_fault,clip_interleave;
static struct clip_store shared_clip;
static struct ciuki_surface_info info[32];
static void *maps[32];
static struct ciuki_message incoming;
int fixture_create(uint32_t w,uint32_t h,uint32_t format)
{
    int fd=4;while(fd<32 && maps[fd])fd++;assert(fd<32);live++;
    info[fd]=(struct ciuki_surface_info){.size=sizeof(info[fd]),.width=w,.height=h,.stride=w*4,.format=format,.allocation_bytes=(w*h*4+4095)&~4095u};
    maps[fd]=calloc(1,info[fd].allocation_bytes);assert(maps[fd]);return fd;
}
int fixture_info(int fd,struct ciuki_surface_info *out) { *out=info[fd];return 0; }
void *fixture_map(int fd,int prot) { (void)prot;return maps[fd]; }
int fixture_unmap(void *p,size_t n) { assert(p && n);unmaps++;return 0; }
int fixture_close(int fd) { if(fd!=3) { assert(live && maps[fd]);live--;free(maps[fd]);maps[fd]=NULL; }return 0; }
int fixture_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    assert(fd==3 && flags==DONTWAIT && m->data[0]==3);sends++;
    if(m->data[1]==DESK_PONG)pongs++;
    if(m->data[1]==DESK_V3_CLIPBOARD) {
        struct desk_packet p;assert(desk_parse(m,1,NULL,&p));
        struct desk_clip_wire reply;void *bytes=NULL;
        clip_request(&shared_clip,1,&p.clip,m->fd_count?maps[m->fds[0]]:NULL,&reply,&bytes);
        if(clip_interleave) {
            struct ciuki_message *ping=&fifo[(fifo_head+fifo_count++)%128];
            desk_v3_message(ping,DESK_PING,4,0,1,1);desk_put32(ping->data+16,99);
            struct ciuki_message *motion=&fifo[(fifo_head+fifo_count++)%128];
            desk_v3_message(motion,DESK_MOTION,40,0,1,1);
            desk_put32(motion->data+28,CIUKI_INPUT_MOTION);
            desk_put32(motion->data+44,123);desk_put32(motion->data+48,100);
            clip_interleave=0;
        }
        int attachment=-1;
        if(bytes) {
            uint32_t w,h;desk_clip_dims(reply.bytes,&w,&h);
            attachment=fixture_create(w,h,CIUKI_SURFACE_XRGB8888);
            memcpy(maps[attachment],bytes,reply.bytes);free(bytes);
        }
        assert(!desk_clip_message(&fifo[(fifo_head+fifo_count++)%128],3,0,&reply,attachment));
    }
    return 0;
}
int fixture_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    assert(fd==3 && flags==DONTWAIT);
    if(recv_fault==1)return 0;                       /* desktop closed the channel */
    if(recv_fault==2) { errno=EIO;return -1; }
    if(fifo_count) { *m=fifo[fifo_head];fifo_head=(fifo_head+1)%128;fifo_count--;return 1; }
    if(!available) { errno=EAGAIN;return -1; }*m=incoming;available=0;return 1;
}
void ciuki_chrome_init(struct ciuki_browser_surface *s) { assert(s); }
void ciuki_chrome_resize(void) { resize_calls++; }
void ciuki_chrome_render(void) {}
void ciuki_chrome_release(void) {}
bool ciuki_chrome_input(const struct ciuki_input_event *e)
{ return e->type==CIUKI_INPUT_MOTION && e->value2<CIUKI_BROWSER_TOP; }
/* The real dispatcher and deskui are exercised by frontend_test.c. */
void ciuki_chrome_dispatch(struct ciuki_browser_surface *s,const struct ciuki_input_event *e)
{
    if(e->type==CIUKI_INPUT_MOTION) { s->mouse_x=e->value;s->mouse_y=e->value2; }
    bool drag=s->buttons && (e->type==CIUKI_INPUT_MOTION || e->type==CIUKI_INPUT_BUTTON);
    if(drag || !ciuki_chrome_input(e))ciuki_browser_input(s,e);
}
/* Browser area round 3: the yield turn. This fixture's chrome takes every
 * input packet but a button release (the real rule: chrome_cursor_test.c). */
bool (*ciuki_turn_yield)(unsigned *,bool *);   /* responsive.c's hook; the surface installs its turn */
static unsigned yield_renders;
bool ciuki_chrome_yield_safe(const struct ciuki_browser_surface *s,const struct desk_packet *p)
{ (void)s;return !(p->opcode==DESK_BUTTON && !p->event.value); }
void ciuki_chrome_yield_render(void) { yield_renders++; }
bool ciuki_chrome_reentered(void) { return false; }
/* Browser area round 4: the frontend's scroll of the last frame (gui.c), the
 * cancel request (responsive.c) and the chrome's command rule (chrome.c,
 * proven by chrome_cursor_test.c), as fixtures that record their calls. */
static unsigned wheel_calls,pointer_calls[3],cancel_requests,cancel_clears,marker_resets;
static int wheel_detents,wheel_y;
static bool bar_takes,cancel_layout_arg,cancel_on_release;
bool ciuki_frontend_yield_wheel(int x,int y,int detents) { (void)x;wheel_calls++;wheel_detents=detents;wheel_y=y;return true; }
/* Browser area round 5: the horizontal wheel, and the scan's classifier
 * (a release is ALL, a press of key 0x2e KEEP_LAYOUT in this fixture). */
static unsigned hwheel_calls,scan_begins;
static int hwheel_steps;
static bool cancel_keep_key;
bool ciuki_frontend_yield_hwheel(int x,int y,int steps) { (void)x;(void)y;hwheel_calls++;hwheel_steps=steps;return true; }
void ciuki_chrome_cancel_scan_begin(const struct ciuki_browser_surface *s,struct ciuki_cancel_scan *st)
{ st->x=s->mouse_x;st->y=s->mouse_y;st->modifiers=0;st->altgr=false;st->pressed=-1;scan_begins++; }
bool ciuki_frontend_yield_pointer(int kind,int x,int y) { (void)x;(void)y;pointer_calls[kind]++;return bar_takes; }
bool (*ciuki_frontend_post_marker)(int,int);
void ciuki_frontend_marker_reset(void) { marker_resets++; }
void ciuki_turn_cancel_request(bool layout) { cancel_requests++;cancel_layout_arg=layout; }
void ciuki_turn_cancel_clear(void) { cancel_clears++; }
int ciuki_chrome_yield_cancels(const struct ciuki_browser_surface *s,const struct desk_packet *p,struct ciuki_cancel_scan *st)
{
    (void)s;(void)st;
    if(cancel_keep_key && p->opcode==DESK_KEY && p->event.type==CIUKI_INPUT_KEY && p->event.code==0x2e && p->event.value)
        return CIUKI_CHROME_CANCEL_KEEP_LAYOUT;
    return cancel_on_release && p->opcode==DESK_BUTTON && p->event.type==CIUKI_INPUT_BUTTON && !p->event.value?
        CIUKI_CHROME_CANCEL_ALL:CIUKI_CHROME_CANCEL_NONE;
}
static void result(unsigned op,uint32_t request)
{
    desk_v3_message(&incoming,DESK_V3_RESULT,8,request,1,1);
    desk_put32(incoming.data+16,op);available=1;
}
static void event(unsigned op,unsigned type,int code,int value,int value2)
{
    desk_v3_message(&incoming,op,40,0,1,1);
    desk_put32(incoming.data+28,type);desk_put32(incoming.data+40,code);
    desk_put32(incoming.data+44,value);desk_put32(incoming.data+48,value2);available=1;
}
/* Browser area round 4: the desktop's input time of the next packet (v3: +32). */
static void stamp(struct ciuki_message *m,uint64_t ns)
{ desk_put32(m->data+32,(uint32_t)ns);desk_put32(m->data+36,(uint32_t)(ns>>32)); }
/* A desktop that sent several packets before the client's next read. */
static void enqueue(unsigned op,unsigned type,int code,int value,int value2)
{
    assert(fifo_count<128);
    event(op,type,code,value,value2);available=0;
    fifo[(fifo_head+fifo_count++)%128]=incoming;
}
extern int (*ciuki_browser_wait)(int,int);
static unsigned waits;
static int wait_input(int channel,int timeout)
{
    assert(channel==3 && timeout==10000);waits++;
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,70,110);return 1;
}
int main(void)
{
    clip_init(&shared_clip);
    ciuki_browser_channel=3;
    nsfb_t *fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
    assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
    struct ciuki_browser_surface *s=ciuki_browser_active;assert(s && sends==2 && live==1);
    result(DESK_CREATE_WINDOW,s->create_request);nsfb_event_t e;assert(!nsfb_event(fb,&e,0));assert(s->ready);
    /* Real NetSurf clipboard callbacks -> bound v3 channel -> G5 store. */
    const char *text="Ciuki\t\xf0\x9f\x90\xb6\n\xc3\xa8";
    clip_interleave=1;
    gui_set_clipboard(text,strlen(text),NULL,0);
    assert(shared_clip.owner==1 && live==1 && s->held_count==1 && pongs==1);
    uint32_t clip_sequence=shared_clip.sequence;
    gui_set_clipboard("\xc0\x80",2,NULL,0);
    assert(shared_clip.sequence==clip_sequence); /* rejected before EMPTY */
    void *copied=NULL;struct desk_clip_wire request={.op=DESK_CLIP_OPEN},reply;
    assert(!clip_request(&shared_clip,2,&request,NULL,&reply,&copied));
    request=(struct desk_clip_wire){.op=DESK_CLIP_GET,.format=DESK_CF_UNICODETEXT};
    assert(!clip_request(&shared_clip,2,&request,NULL,&reply,&copied));
    char *decoded=NULL;assert(!clip_text_decode(copied,reply.bytes,&decoded));
    assert(!strcmp(decoded,text));free(copied);free(decoded);
    request=(struct desk_clip_wire){.op=DESK_CLIP_EMPTY};
    assert(!clip_request(&shared_clip,2,&request,NULL,&reply,&copied));
    uint8_t win32[]={ 'P',0,0x15,0x04,13,0,10,0,0,0 };
    request=(struct desk_clip_wire){.op=DESK_CLIP_PUT,.format=DESK_CF_UNICODETEXT,.bytes=sizeof(win32)};
    assert(!clip_request(&shared_clip,2,&request,win32,&reply,&copied));
    request=(struct desk_clip_wire){.op=DESK_CLIP_CLOSE};
    assert(!clip_request(&shared_clip,2,&request,NULL,&reply,&copied));
    char *pasted=NULL;size_t pasted_len=0;gui_get_clipboard(&pasted,&pasted_len);
    assert(pasted_len==4 && !strcmp(pasted,"P\xd0\x95\n"));free(pasted);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==123);
    /* An asynchronous connection-wide notification must not be discarded. */
    struct desk_clip_wire changed={.kind=DESK_CLIP_CHANGED,.sequence=12345};
    assert(!desk_clip_message(&incoming,3,0,&changed,-1));available=1;
    assert(!nsfb_event(fb,&e,0) && du_clip_observed()==12345 && live==1);
    unmaps=0;pongs=0; /* following legacy checks count window mappings only */
    puts("PASS FX-24B NetSurf clipboard: UTF-8/UTF-16 between programs, page callbacks, held input, PING, notifications and attachment cleanup");
    event(DESK_MOTION,CIUKI_INPUT_MOTION,0,50,100);assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.y==42);
    event(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1,0);assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_KEY_DOWN);
    /* Drag remains content-owned while crossing over the toolbar. */
    event(DESK_MOTION,CIUKI_INPUT_MOTION,0,60,5);assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.y==-53);
    event(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_KEY_UP && !s->buttons);
    event(DESK_MOTION,CIUKI_INPUT_MOTION,0,60,5);assert(!nsfb_event(fb,&e,0));
    desk_v3_message(&incoming,DESK_CONFIGURE,32,0,1,1);
    desk_put32(incoming.data+16,800);desk_put32(incoming.data+20,600);desk_put32(incoming.data+24,1);desk_put32(incoming.data+28,9);available=1;
    assert(!nsfb_event(fb,&e,0) && s->swap_request && live==2);
    result(DESK_V3_RESIZE,s->swap_request);assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_RESIZE && e.value.resize.w==800 && e.value.resize.h==520);
    assert(live==1 && resize_calls==1);
    uint8_t *pixels;int stride;nsfb_get_buffer(fb,&pixels,&stride);assert(pixels==(uint8_t *)s->current.back+58*stride && stride==3200);
    nsfb_free(fb);assert(!ciuki_browser_active && !live && unmaps==2);
    /* f6-19: a Programs-menu launch has no --channel-fd; the registered surface
     * opens the desktop channel the launcher mapped at fd 3 (the 1.0.0 alpha
     * T23 trial died with "Unable to initialise framebuffer" here). */
    ciuki_browser_channel=-1;sends=0;
    fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
    assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
    s=ciuki_browser_active;assert(s && s->connection.channel==CIUKI_BROWSER_CHANNEL_FD && sends==2 && live==1);
    result(DESK_CREATE_WINDOW,s->create_request);assert(!nsfb_event(fb,&e,0) && s->ready);
    nsfb_free(fb);assert(!ciuki_browser_active && !live && ciuki_browser_channel==-1);
    /* A static browser has one ten-second wait, then dispatches the new input
     * on the following turn. The frontend passes the real scheduler timeout. */
    fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
    assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
    s=ciuki_browser_active;result(DESK_CREATE_WINDOW,s->create_request);assert(!nsfb_event(fb,&e,0));
    ciuki_browser_wait=wait_input;
    assert(!nsfb_event(fb,&e,10000) && waits==1);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && waits==1);
    ciuki_browser_wait=NULL;nsfb_free(fb);assert(!ciuki_browser_active && !live);
    puts("PASS F2-98c NetSurf chrome: 10 s idle wait, input dispatched in one turn");
    /* f6-20: one UI turn drains the whole channel (not one input packet per
     * turn) and coalesces consecutive pointer motion around input edges. */
    fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
    assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
    s=ciuki_browser_active;result(DESK_CREATE_WINDOW,s->create_request);assert(!nsfb_event(fb,&e,0) && s->ready);
    assert(ciuki_ui_pump);
    for(int i=0;i<3;i++)enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,50+i,100);
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1,0);
    for(int i=0;i<2;i++)enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,70+i,110);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==52 && !fifo_count && s->count==2);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_KEY_DOWN && e.value.keycode==NSFB_KEY_MOUSE_1);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==71 && e.value.vector.y==52);
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_KEY_UP && !s->buttons);
    /* Keepalive during a long layout/paint: the pump reads everything the
     * desktop queued (100 motions and a PING) without processing it. */
    for(int i=0;i<100;i++)enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,100+i,120);
    desk_v3_message(&fifo[(fifo_head+fifo_count++)%128],DESK_PING,4,0,1,1);
    desk_put32(fifo[(fifo_head+fifo_count-1)%128].data+16,77);
    unsigned before_pongs=pongs;
    ciuki_ui_pump();
    assert(!fifo_count && s->held_count==2 && s->pumps==1 && !s->ping && pongs==before_pongs && !s->count);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==199);
    assert(!s->held_count && pongs==before_pongs+1 && !s->closed);
    /* fx-11: a top-level layout may run 10 s, so the pump never stops reading
     * (the desktop drops a client silent for 5 s with a full queue). Input
     * past a full ring is dropped and counted, a later PING replaces the
     * newest held input, and the dropped key release is resynchronised. */
    unsigned overflows=s->overflows;
    enqueue(DESK_KEY,CIUKI_INPUT_KEY,0x2a,1,0);   /* Left Shift: its release is lost */
    for(int i=0;i<100;i++)enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,!(i&1),0);
    enqueue(DESK_KEY,CIUKI_INPUT_KEY,0x2a,0,0);
    desk_v3_message(&fifo[(fifo_head+fifo_count++)%128],DESK_PING,4,0,1,1);
    desk_put32(fifo[(fifo_head+fifo_count-1)%128].data+16,78);
    before_pongs=pongs;
    ciuki_ui_pump();
    assert(!fifo_count && s->held_count==CIUKI_BROWSER_HELD && s->held_resync && s->overflows==overflows+39);
    assert(s->held[(s->held_head+CIUKI_BROWSER_HELD-1)%CIUKI_BROWSER_HELD].opcode==DESK_PING && pongs==before_pongs);
    unsigned turns=0,down=0;bool released=false;
    while(nsfb_event(fb,&e,0)) {
        assert(++turns<1000);
        if(e.type==NSFB_EVENT_KEY_DOWN && e.value.keycode!=NSFB_KEY_MOUSE_1)down=e.value.keycode;
        if(e.type==NSFB_EVENT_KEY_UP && down && (unsigned)e.value.keycode==down)released=true;
    }
    assert(down==NSFB_KEY_LSHIFT && released && !s->keys[0x2a] && !s->buttons && !s->held_count && !s->held_resync);
    assert(pongs==before_pongs+1 && !s->closed);
    nsfb_free(fb);assert(!ciuki_browser_active && !live && !ciuki_ui_pump);
    puts("PASS f6-20 channel drain: whole channel per UI turn, motion coalesced, keepalive pump holds packets");
    puts("PASS fx-11 keepalive: full hold ring drops input (counted, keys released after), never control packets or the channel");
    /* f6-20: every QUIT carries the surface's reason; EAGAIN never quits. */
    static const struct { int fault; unsigned op; const char *reason; int detail; } quits[]={
        {1,0,"channel-eof",0},{2,0,"channel-error",EIO},
        {0,DESK_CLOSE_REQUEST,"desktop-close-request",0},{0,DESK_CLOSED,"desktop-closed",0}};
    for(unsigned i=0;i<sizeof(quits)/sizeof(*quits);i++) {
        fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
        assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
        s=ciuki_browser_active;result(DESK_CREATE_WINDOW,s->create_request);
        assert(!nsfb_event(fb,&e,0) && s->ready && !s->closed && !s->close_reason);
        assert(!nsfb_event(fb,&e,0) && !s->closed);
        if(quits[i].op) { desk_v3_message(&incoming,quits[i].op,0,0,1,1);available=1; }
        recv_fault=quits[i].fault;
        assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_CONTROL && e.value.controlcode==NSFB_CONTROL_QUIT);
        assert(s->closed && !strcmp(s->close_reason,quits[i].reason) && s->close_detail==quits[i].detail);
        recv_fault=0;nsfb_free(fb);assert(!ciuki_browser_active && !live);
    }
    /* Browser area round 3: a yield turn inside a layout pass answers PING,
     * hands input to the chrome from the oldest packet on, queues the page's
     * input, stops at the first packet that could run a command (kept with
     * everything after it, in order) and presents; the main loop resumes. */
    fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
    assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
    s=ciuki_browser_active;result(DESK_CREATE_WINDOW,s->create_request);assert(!nsfb_event(fb,&e,0) && s->ready);
    assert(ciuki_turn_yield);
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,80,100);
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1,0);
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);     /* the chrome cannot take it now */
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,90,100);  /* so this waits behind it */
    desk_v3_message(&fifo[(fifo_head+fifo_count++)%128],DESK_PING,4,0,1,1);
    desk_put32(fifo[(fifo_head+fifo_count-1)%128].data+16,79);
    before_pongs=pongs;unsigned renders=yield_renders;uint64_t presents=s->stats.presents;
    unsigned packets=0;bool held=false;
    assert(ciuki_turn_yield(&packets,&held) && packets==3 && held);   /* PING, motion, press */
    assert(pongs==before_pongs+1 && yield_renders==renders+1 && !fifo_count);
    assert(s->held_count==2 && s->held[s->held_head].opcode==DESK_BUTTON && !s->held[s->held_head].event.value);
    assert(s->count==2 && s->buttons);                                  /* queued for the page, not dispatched */
    (void)presents;
    /* nothing new: the next yield turn takes nothing out of order */
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,95,100);
    assert(!ciuki_turn_yield(&packets,&held) && !packets && held && s->held_count==2);
    /* the main loop: queued page events first, then the held ring in order */
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==80);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_KEY_DOWN && e.value.keycode==NSFB_KEY_MOUSE_1);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_KEY_UP && !s->buttons);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==95);
    assert(!s->held_count && !nsfb_event(fb,&e,0));
    /* after a main-loop turn the hand-over resumes */
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,99,100);
    assert(ciuki_turn_yield(&packets,&held) && packets==1 && !held && s->count==1);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE && e.value.vector.x==99);
    nsfb_free(fb);assert(!ciuki_browser_active && !live && !ciuki_turn_yield);
    puts("PASS browser area round 3 yield turn: PING answered, chrome-safe input taken in order, page input queued, the first held packet keeps the rest behind it");
    /* Browser area round 4: in a yield turn the page's wheel goes to the
     * frontend at once (the last frame moves), not into the queue; a press
     * a scroll bar takes is not queued either, and its button stays known
     * so the release reaches the bar after the operation; motion is always
     * also queued; the input-to-screen lag is measured from the desktop's
     * input time to the present. */
    fb=nsfb_new(NSFB_SURFACE_CIUKI);assert(fb);
    assert(!nsfb_set_geometry(fb,640,422,NSFB_FMT_XRGB8888));assert(!nsfb_init(fb));
    s=ciuki_browser_active;result(DESK_CREATE_WINDOW,s->create_request);assert(!nsfb_event(fb,&e,0) && s->ready);
    assert(ciuki_frontend_post_marker && !ciuki_frontend_post_marker(0,100));   /* nothing queued: no marker */
    struct ciuki_browser_lag_stats lag0=ciuki_browser_lag;
    struct timespec now_ts;clock_gettime(CLOCK_MONOTONIC,&now_ts);
    uint64_t now_ns=(uint64_t)now_ts.tv_sec*1000000000u+(uint64_t)now_ts.tv_nsec;
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,80,200);
    enqueue(DESK_MOTION,CIUKI_INPUT_WHEEL,0,-1,0);stamp(&fifo[(fifo_head+fifo_count-1)%128],now_ns-20000000u);
    assert(ciuki_turn_yield(&packets,&held) && packets==2 && !held);
    assert(wheel_calls==1 && wheel_detents==-1 && wheel_y==200-CIUKI_BROWSER_TOP);
    assert(s->count==1 && s->events[s->head].type==NSFB_EVENT_MOVE_ABSOLUTE);   /* the motion only */
    assert(ciuki_browser_lag.scroll_samples==lag0.scroll_samples+1 && ciuki_browser_lag.scroll_max_ns>=20000000u &&
           ciuki_browser_lag.scroll_over_frame==lag0.scroll_over_frame+1);
    /* a marker behind the queued motion: the frontend sees the motion first */
    assert(ciuki_frontend_post_marker(0,100));
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_MOVE_ABSOLUTE);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_CIUKI_SCROLLED && e.value.vector.y==100 && !s->count);
    /* the scroll bar: the press and the release are the bar's, motion is queued too */
    bar_takes=true;
    unsigned presses=pointer_calls[1],moves=pointer_calls[0],releases=pointer_calls[2];
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1,0);
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,82,230);
    assert(ciuki_turn_yield(&packets,&held) && packets==2 && pointer_calls[1]==presses+1 && pointer_calls[0]==moves+1);
    assert(s->buttons==2u && s->count==1);
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);   /* blocked by this fixture's chrome rule: the main loop's */
    assert(!ciuki_turn_yield(&packets,&held) && held);
    while(nsfb_event(fb,&e,0)) {}
    assert(!s->buttons && pointer_calls[2]==releases);   /* the release reached the frontend's queue (the bar, in fbtk) */
    bar_takes=false;
    /* Browser area round 5: the horizontal wheel goes to the frontend too */
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,90,210);
    enqueue(DESK_MOTION,CIUKI_INPUT_HWHEEL,0,2,0);
    {
        unsigned queued=s->count;
        assert(ciuki_turn_yield(&packets,&held) && packets==2 && !held);
        assert(hwheel_calls==1 && hwheel_steps==2 && s->count==queued+1);   /* the motion only */
    }
    while(nsfb_event(fb,&e,0)) {}
    puts("PASS browser area round 5 surface: the horizontal wheel moves the last frame in the yield turn (not queued)");
    puts("PASS browser area round 4 surface: page wheel to the frontend in the yield turn (not queued), scroll-bar press kept known for its release, motion still queued, markers behind queued events, input-to-screen lag from the desktop's input time");
    /* Browser area round 4: a held command (here a button release the
     * fixture's chrome calls a command) asks the operation to end; with a
     * page click queued before it the layout is kept; DESK_CLOSE_REQUEST
     * always asks; the main loop's drain clears the request. */
    cancel_on_release=true;
    unsigned requests=cancel_requests,clears=cancel_clears;
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);
    assert(!ciuki_turn_yield(&packets,&held) && held && cancel_requests==requests+1 && cancel_layout_arg);
    while(nsfb_event(fb,&e,0)) {}
    assert(cancel_clears>clears && !s->held_count);
    enqueue(DESK_MOTION,CIUKI_INPUT_MOTION,0,80,200);
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,1,0);   /* a page click: queued */
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);   /* its release is this fixture's command */
    assert(ciuki_turn_yield(&packets,&held) && held && cancel_requests==requests+2 && !cancel_layout_arg);
    while(nsfb_event(fb,&e,0)) {}
    /* Browser area round 5: every held packet is classified; one command
     * that reads the layout anywhere in the sequence keeps the pass, and
     * nothing is asked without a command */
    unsigned begins=scan_begins;
    cancel_keep_key=true;
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);   /* ALL (held: blocks the hand-over) */
    enqueue(DESK_KEY,CIUKI_INPUT_KEY,0x2e,1,0);      /* then KEEP_LAYOUT, behind it */
    assert(!ciuki_turn_yield(&packets,&held) && held && cancel_requests==requests+3 && !cancel_layout_arg && scan_begins==begins+1);
    while(nsfb_event(fb,&e,0)) {}
    cancel_keep_key=false;
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);
    enqueue(DESK_KEY,CIUKI_INPUT_KEY,0x2e,1,0);      /* not a command now */
    assert(!ciuki_turn_yield(&packets,&held) && held && cancel_requests==requests+4 && cancel_layout_arg);
    while(nsfb_event(fb,&e,0)) {}
    cancel_on_release=false;
    enqueue(DESK_BUTTON,CIUKI_INPUT_BUTTON,1,0,0);   /* held, but no command */
    assert(!ciuki_turn_yield(&packets,&held) && held && cancel_requests==requests+4);
    while(nsfb_event(fb,&e,0)) {}
    requests+=2;
    puts("PASS browser area round 5 cancel scan: every held packet classified with the scan state, a layout-reading command anywhere keeps the pass, no request without a command");
    desk_v3_message(&fifo[(fifo_head+fifo_count++)%128],DESK_CLOSE_REQUEST,0,0,1,1);
    assert(!ciuki_turn_yield(&packets,&held) && held && cancel_requests==requests+3 && cancel_layout_arg);
    assert(nsfb_event(fb,&e,0) && e.type==NSFB_EVENT_CONTROL && e.value.controlcode==NSFB_CONTROL_QUIT && s->closed);
    /* a queue overflow drops the markers in it */
    unsigned resets=marker_resets;
    for(unsigned i=0;i<CIUKI_BROWSER_EVENTS+1;i++) { struct ciuki_input_event k={.type=CIUKI_INPUT_KEY,.code=0x148,.value=1};ciuki_browser_input(s,&k); }
    assert(marker_resets==resets+1 && s->overflows);
    nsfb_free(fb);assert(!ciuki_browser_active && !live && !ciuki_frontend_post_marker);
    puts("PASS browser area round 4 cancellation: a held command asks the operation to end (layout kept behind a queued page click), DESK_CLOSE_REQUEST asks too, the main loop clears it; a queue overflow drops the markers");
    puts("NetSurf registered Ciuki surface: constructor, viewport, content drag, resize and cleanup passed");
    puts("PASS f6-20 surface QUIT reasons: channel EOF/error, desktop close request and CLOSED");
    assert(du_clip_open()==-ENOSYS);clip_destroy(&shared_clip);
    puts("PASS f6-19 launch without --channel-fd: the surface opens the inherited desktop channel at fd 3");fflush(stdout);return 0;
}
